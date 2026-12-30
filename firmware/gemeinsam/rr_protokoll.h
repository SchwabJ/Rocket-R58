// Protokoll Netzrechner (ESP32-S3) <-> Regelrechner (STM32G071). Beschreibung: protokoll/regel_protokoll.md
// Eine Quelle für beide Rechner. Keine dynamische Speicherverwaltung, keine Abhängigkeiten außer stdint/stdbool.
//
// Leitung: UART 115200 8N1. Rahmen auf der Leitung: COBS(Inhalt) 0x00
// Inhalt: [Version][Typ][Folge][Nutzdaten ...][CRC16 lo][CRC16 hi]
// CRC-16/CCITT-FALSE (Poly 0x1021, Start 0xFFFF) über Version..Nutzdaten.
// Alle Felder Little Endian, einzeln gepackt (nie Structs roh kopieren).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "rr_einst.h"

#ifdef __cplusplus
extern "C" {
#endif

#define RR_VERSION 1
#define RR_NUTZ_MAX 160                    // größte Nutzlast
#define RR_INHALT_MAX (3 + RR_NUTZ_MAX + 2)
#define RR_LEITUNG_MAX (RR_INHALT_MAX + RR_INHALT_MAX / 254 + 2)   // COBS-Überhang + Trennzeichen

#define RR_T_UNGUELTIG INT16_MIN           // Temperatur/Druck ungültig
#define RR_U16_UNGUELTIG 0xFFFFu

// Zeiten
#define RR_HERZ_MS 200                     // S3 sendet spätestens alle 200 ms etwas
#define RR_VERBINDUNG_WEG_MS 1000          // STM32: so lange nichts Gültiges = Verbindung weg
#define RR_STANDBY_OHNE_S3_MS (15UL * 60UL * 1000UL)   // danach geht der STM32 in Standby
#define RR_STATUS_MS 100                   // STM32 sendet STATUS alle 100 ms
#define RR_WIEDERHOLEN_MS 100              // S3 wiederholt einen unbeantworteten Befehl
#define RR_WIEDERHOLUNGEN 3
#define RR_WIEDERHOLFENSTER_MS 1000        // so lange gilt gleiche Folge + Befehl + Argument als Wiederholung, danach als neu

// ------------------------------------------------------------------ Nachrichtentypen
typedef enum {
    // S3 -> STM32
    RR_HALLO = 0x01,          // u16 s3_version
    RR_HERZ = 0x02,           // keine Nutzdaten
    RR_BEFEHL = 0x03,         // u8 befehl, i32 argument
    RR_EINST_LESEN = 0x05,    // u16 schluessel
    RR_EINST_SCHREIBEN = 0x06,// u16 schluessel, i32 wert
    // nur an geraet = 2 (Originalplatine mit eigener Software)
    RR_ANZ_SCHREIBEN = 0x07,  // u16 vp, dann 1 … RR_ANZ_WORTE × u16: Werte des ESP ans Display an CN5, siehe rr_anz_vp_erlaubt()
    RR_DIAG_LESEN = 0x08,     // keine Nutzdaten, Antwort RR_DIAG
    RR_MINI = 0x09,           // u8: ein Byte für den Shot-Timer an CN9, die Platine reicht es mit 9600 Baud durch. Das nächste nach RR_ANTWORT oder 11,5 ms
    RR_ANZ_ROH = 0x0A,        // 0 … RR_ANZ_ROH_MAX Byte 1:1 ans Display an CN5, ab fw_version 0x0108. Siehe „Roh-Modus“
    RR_LADER = 0x10,          // u8 rr_lader_op_t, dann je Befehl (siehe dort); versteht nur der Lader im Chip
    // STM32 -> S3
    RR_HALLO_ANTWORT = 0x80,  // siehe rr_hallo_antwort_t
    RR_STATUS = 0x81,         // siehe rr_status_t
    RR_EREIGNIS = 0x82,       // siehe rr_ereignis_t
    RR_ANTWORT = 0x83,        // siehe rr_antwort_t
    RR_EINST = 0x84,          // siehe rr_einst_wert_t
    RR_ROH = 0x85,            // Rohwerte, 2 × je s in Einrichtung und Service, sonst alle 5 s; siehe rr_roh_t
    // nur von geraet = 2
    RR_ANZEIGE = 0x86,        // Ereignis am Display an CN5, siehe rr_anzeige_t
    RR_DIAG = 0x87,           // siehe rr_diag_t
    RR_ANZ_ROH_ANTWORT = 0x88,   // 1 … 80 Byte 1:1 vom Display, nur im Roh-Modus
    RR_LADER_ANTWORT = 0x90,  // siehe rr_lader_antwort_t: auf jeden RR_LADER, dazu von selbst alle 500 ms
} rr_typ_t;

// ------------------------------------------------------------------ Befehle (S3 -> STM32)
typedef enum {
    RR_B_EIN = 1,             // aus Standby/Eco in Betrieb (Füllen, Aufheizen)
    RR_B_STANDBY = 2,
    RR_B_ECO = 3,             // arg 1 = Eco jetzt, 0 = Eco verlassen
    RR_B_QUITTIEREN = 4,      // arg = Fehlernummer (1..32), 0 = alle quittierbaren
    RR_B_SPUELEN = 5,         // Rückspülen starten (Hebel muss oben sein)
    RR_B_ENTKALKEN = 6,       // Entkalkungsablauf starten
    RR_B_ABBRUCH = 7,         // laufenden Ablauf (Spülen, Entkalken, Einrichtungsschritt, Selbstabstimmung) abbrechen
    RR_B_EINRICHTUNG = 8,     // arg = Einrichtungsschritt rr_einricht_t (starten)
    RR_B_EINGABE = 9,         // Eingabe für den laufenden Einrichtungsschritt (arg je Schritt, z. B. Manometer mbar)
    RR_B_SERVICE = 10,        // arg 1 = Service-Betrieb an, 0 = aus
    RR_B_AUSGANG = 11,        // arg = (Ausgang rr_ausgang_t << 8) | an; nur im Service
    RR_B_TARA = 12,           // Waage tarieren
    RR_B_ABSTIMMEN = 13,      // PID-Selbstabstimmung: arg 0 = Kaffee, 1 = Dampf
    RR_B_NEUSTART = 14,       // STM32 neu starten (nur im Standby)
    RR_B_BOOTLOADER = 15,     // arg = RR_BOOTLOADER_MAGIE: in den Systemspeicher-Bootloader springen (nur Standby)
    RR_B_WERKSEINSTELLUNG = 16,  // arg = RR_WERK_MAGIE: alle Einstellungen auf Werkswerte (Kennlinie weg)
    RR_B_ZEIT = 17,           // arg = Unix-Zeit (s), nur für Ereignisse und Laufzeitzähler
    RR_B_BEZUG_STOP = 18,     // Pumpe im laufenden Bezug aus (Zielgewicht erreicht), bis der Hebel unten ist; arg 0
    RR_B_ORTSZEIT = 19,       // arg = Sekunden seit 1970 in Ortszeit samt Sommerzeit: stellt die Uhr am Display. Nur geraet = 2
    RR_B_ANZEIGE_SEITE = 20,  // arg = Seite des ESP am Display (rr_anz_seite_esp()). Abgelehnt, solange dort Standby, Bezug oder ein Fehler steht
    RR_B_ANZEIGE_KALENDER = 21,  // arg 0/1: Schalter „Kalender“ im Menü (VP 1102), den schreibt nur der Kern
    RR_B_ANZEIGE_LICHT = 22,  // Helligkeit des Displays und Status-LED, ab fw_version RR_ANZ_LICHT_AB. arg = rr_licht_arg(). Nur im RAM: nach jedem Verbinden neu
    // 23 gehört dem Zweig „bruehgruppe“
    RR_B_ANZEIGE_SCHONER = 24,  // großes Display dunkelt von selbst ab, ab fw_version RR_SCHONER_AB. arg = Sekunden | Stufe << 16. Nur im RAM
} rr_befehl_t;

#define RR_BOOTLOADER_MAGIE 0x424F4F54   // "BOOT"
#define RR_WERK_MAGIE 0x57455246         // "WERF"

// ------------------------------------------------------------------ Ergebnisse
typedef enum {
    RR_OK = 0,
    RR_ABGELEHNT = 1,         // allgemein
    RR_UNBEKANNT = 2,         // Typ, Befehl oder Schlüssel unbekannt
    RR_FALSCHER_ZUSTAND = 3,  // z. B. Service nur im Standby
    RR_GRENZE = 4,            // Wert außerhalb min/max
    RR_FEHLER_AKTIV = 5,      // verriegelter Fehler verhindert es
    RR_URSACHE_BESTEHT = 6,   // Quittieren abgelehnt, Ursache noch da
    RR_KEINE_KENNLINIE = 7,   // Heizen ohne NTC-Kennlinie
    RR_FLASH = 8,             // Speichern im Flash fehlgeschlagen
    RR_SCHALTER_AUS = 9,      // Netzschalter der Maschine ist aus: nichts, was Lasten braucht, startet
} rr_ergebnis_t;

// ------------------------------------------------------------------ Zustände
typedef enum {
    RR_Z_START = 0,
    RR_Z_SELBSTTEST = 1,
    RR_Z_EINRICHTUNG = 2,     // keine gültige Kennlinie oder Einrichtung läuft; Heizen gesperrt außer im Schritt
    RR_Z_STANDBY = 3,
    RR_Z_FUELLEN = 4,         // Erstfüllung Dampfkessel nach EIN
    RR_Z_AUFHEIZEN = 5,
    RR_Z_BEREIT = 6,
    RR_Z_BEZUG = 7,
    RR_Z_SPUELEN = 8,
    RR_Z_ENTKALKEN = 9,
    RR_Z_ECO = 10,
    RR_Z_SERVICE = 11,
    RR_Z_FEHLER = 12,         // verriegelter Fehler mit Abschaltung
} rr_zustand_t;

// Einrichtungsschritte (Entwurf §9)
typedef enum {
    RR_ES_KEINER = 0,
    RR_ES_ANSCHLUESSE = 1,    // Rohwerte zeigen, Hebel betätigen lassen
    RR_ES_NTC_KALT = 2,       // R bei Raumtemperatur gegen Platinen-NTC -> Nenngröße
    RR_ES_NTC_SIEDEN = 3,     // Dampfhahn offen, Siedeplateau -> B-Wert
    RR_ES_MANOMETER = 4,      // Gegenprobe: 120 °C, Eingabe Manometer (mbar) per RR_B_EINGABE
    RR_ES_FUELLEN = 5,        // Dampfkessel füllen
    RR_ES_ENTLUEFTEN = 6,     // Kaffeekessel entlüften (Hebel)
    RR_ES_HEIZSTROM = 7,      // je Heizung 10 s allein: Stromsprung messen
    RR_ES_AUFHEIZEN = 8,      // erstes Aufheizen, Aufheizraten lernen
    RR_ES_ABSTIMMEN = 9,      // PID-Selbstabstimmung beider Kessel
    RR_ES_FERTIG = 10,
} rr_einricht_t;

// Ausgänge (Bitnummern in rr_status_t.ausgaenge, Nummern für RR_B_AUSGANG). Festwasser- und Tankventil sind zwei
// logische Ausgänge auf demselben Relais K3 (X1 Pol 2, Einlassventil): geklemmt ist je nach Aufbau EV.R oder EV.TAN, der
// Kern setzt das Bit passend zur Einstellung wasserquelle. Das Hauptrelais hat kein Bit hier, siehe rr_status_t.netz.
typedef enum {
    RR_A_PUMPE = 0, RR_A_FUELLVENTIL = 1, RR_A_FESTWASSER = 2, RR_A_TANKVENTIL = 3,
    RR_A_SSR_KAFFEE = 4, RR_A_SSR_DAMPF = 5, RR_A_LEBENSZEICHEN = 6, RR_A_STATUS_LED = 7,
    RR_A_ANZAHL = 8
} rr_ausgang_t;

// Eingänge (Bits in rr_status_t.eingaenge). RR_I_STROM: Gesamtstromsensor U14 plausibel (Gleichanteil um V5/2).
enum { RR_I_HEBEL = 0, RR_I_FUSE_EXT = 1, RR_I_FUSE_LICHT = 2, RR_I_FREIGABE = 3, RR_I_STROM = 4 };

// Netzseite (Bits in rr_status_t.netz): Netzschalter der Maschine (Signalgeber über Optokoppler), Hauptrelais K6
// (Soll = angesteuert, Ist = Rücklesen: L hinter dem Relais führt Spannung), Lasten freigegeben (Hauptrelais bestätigt).
enum {
    RR_N_SCHALTER = 1u << 0,      // Netzschalter ein (entprellt)
    RR_N_HR_SOLL = 1u << 1,       // Hauptrelais angesteuert
    RR_N_HR_IST = 1u << 2,        // Rücklesen: Spannung hinter dem Hauptrelais
    RR_N_LASTEN_FREI = 1u << 3,   // SSR und K1–K3 dürfen schalten (Hauptrelais angezogen und bestätigt)
};

// Sonde/Leck
typedef enum { RR_S_TROCKEN = 0, RR_S_NASS = 1, RR_S_UNBEKANNT = 2, RR_S_AUS = 3 } rr_sonde_t;

// Fehler: Nummer n = Bit (n) in den Masken (Bit 0 unbenutzt). Entwurf §6.6.
typedef enum {
    RR_F_NTC_KAFFEE = 1, RR_F_NTC_DAMPF = 2, RR_F_NTC_3 = 3,
    RR_F_UEBERTEMP_KAFFEE = 4, RR_F_UEBERTEMP_DAMPF = 5,
    RR_F_KEIN_ANSTIEG_KAFFEE = 6, RR_F_KEIN_ANSTIEG_DAMPF = 7,
    RR_F_TROCKEN_KAFFEE = 8, RR_F_TROCKEN_DAMPF = 9,
    RR_F_SSR_KLEBT_KAFFEE = 10, RR_F_SSR_KLEBT_DAMPF = 11,
    RR_F_FUELLZEIT = 12, RR_F_SONDE = 13, RR_F_LECK = 14, RR_F_FREIGABE = 15,
    RR_F_PLATINE_HEISS = 16, RR_F_STROM_UNPLAUSIBEL = 17, RR_F_EFUSE = 18, RR_F_WASSERMANGEL = 19,
    RR_F_NEUSTART = 20, RR_F_KEINE_KENNLINIE = 21, RR_F_EINSTELLUNGEN = 22, RR_F_STROM_MASCHINE = 23,
    RR_F_SELBSTTEST = 24, RR_F_PUMPE_PAUSE = 25,
    RR_F_HR_ZIEHT_NICHT = 26, RR_F_HR_KLEBT = 27,
    RR_F_ANZAHL = 28
} rr_fehler_t;

// Flags in rr_status_t.flags
enum {
    RR_FL_KENNLINIE = 1u << 0,    // gültige Kennlinien für Kaffee und Dampf
    RR_FL_EINRICHTUNG = 1u << 1,  // Einrichtung nicht abgeschlossen
    RR_FL_VERBINDUNG = 1u << 2,   // STM32 sieht den S3
    RR_FL_SERVICE = 1u << 3,
    RR_FL_STROMGRENZE = 1u << 4,  // Lastverteilung greift gerade
    RR_FL_SELBSTTEST_OK = 1u << 5,
    // nur geraet = 2
    RR_FL_ANZEIGE = 1u << 6,      // das Display an CN5 antwortet
    RR_FL_UHR = 1u << 7,          // die Uhr am Display ist gestellt (sonst schickt der ESP RR_B_ORTSZEIT)
};

// ------------------------------------------------------------------ Nutzdaten
// Gerätekennung in HALLO_ANTWORT: auf welcher Platine der Regelrechner sitzt. Das Feld kam ans Ende der
// Nachricht; es wird nur gesendet, wenn es genannt ist. Der STM32 der Ersatzplatine nennt es nicht und sendet deshalb
// unverändert 10 Byte (siehe protokoll/regel_protokoll.md, „Gerätekennung“).
typedef enum {
    RR_G_NICHT_GENANNT = 0,   // Nachricht mit 10 Byte: es gilt, was der S3 von seiner eigenen Platine weiß
    RR_G_ERSATZPLATINE = 1,   // STM32G071 auf der Ersatzplatine Rev. A
    RR_G_ORIGINALPLATINE = 2, // eigene Software auf dem Rocket-Chip (MC9S08PA32A) der Originalplatine
} rr_geraet_t;

typedef struct {
    uint16_t fw_version;      // STM32-Firmware (Major << 8 | Minor)
    uint32_t bild_crc;        // CRC32 des laufenden Abbilds
    uint8_t reset_ursache;    // RCC_CSR-Bits verdichtet: 1 Netz, 2 Pin, 3 IWDG, 4 Software, 5 Brownout
    uint16_t einst_version;   // Layout-Version der Einstellungen
    uint8_t protokoll;        // = RR_VERSION
    uint8_t geraet;           // rr_geraet_t; 0 wird nicht gesendet (Nachricht dann 10 statt 11 Byte)
} rr_hallo_antwort_t;

typedef struct {
    uint32_t laufzeit_ms;
    uint8_t zustand;          // rr_zustand_t
    uint8_t schritt;          // rr_einricht_t (in EINRICHTUNG) bzw. Ablaufschritt
    uint8_t flags;
    uint32_t fehler_aktiv;    // Ursache besteht gerade
    uint32_t fehler_verriegelt;  // wartet auf Quittung
    int16_t t_kaffee, t_dampf, t_ntc3, t_platine;   // 0,01 °C, RR_T_UNGUELTIG
    int16_t soll_kaffee, soll_dampf;                // wirksamer Sollwert (Eco eingerechnet), 0,01 °C
    uint8_t stell_kaffee, stell_dampf;              // Stellgröße 0..100 %
    uint8_t ausgaenge;        // Bits rr_ausgang_t (Ist-Zustand der Pins)
    uint8_t eingaenge;        // Bits RR_I_*
    uint8_t netz;             // Bits RR_N_* (Netzschalter, Hauptrelais Soll/Ist, Lasten frei)
    uint8_t sonde_kessel, sonde_tank, leck;         // rr_sonde_t
    int16_t druck[3];         // mbar, RR_T_UNGUELTIG = nicht angeschlossen
    uint16_t strom_maschine_ma;   // Gesamtstrom der Maschine (U14 ACS724-65AB, ohne Netzteil), RR_U16_UNGUELTIG
    uint16_t bezug_ds;        // laufender/letzter Bezug in 0,1 s. Hauptplatine ab 1.12: ab dem Ende des Vorbrühens, bis dahin 0
    uint16_t bezug_ml10;      // Volumen in 0,1 ml (0 ohne Durchflussmesser)
    int32_t waage_cg;         // Waage in 0,01 g, INT32_MIN = keine
    uint16_t v5_mv, frei_mv;  // 5-V-Sensorbezug, 5V_FREI
    uint16_t pumpe_s;         // Pumpenlaufzeit im aktuellen Schonungsfenster
    uint8_t pumpe_pwm;        // Steuerausgang Pumpe (PC8, J11) in %, 0xFF = PWM-Modus aus
} rr_status_t;

typedef struct {
    uint32_t r_ntc[3];        // Widerstand Kaffee, Dampf, NTC 3 in Ohm (0 = kurz, UINT32_MAX = offen)
    uint32_t r_platine;       // Platinen-NTC in Ohm
    uint16_t sonde_hub[2];    // Hub der Sondenknoten Kessel/Tank in 0,01 % (RR_U16_UNGUELTIG = keine Messung)
    uint16_t leck_promille;   // Lecksensor: Spannung relativ zum Trockenwert, ‰
    uint16_t druck_mv[3];     // Sensorspannung vor dem Teiler in mV
    uint16_t vdda_mv;         // aus VREFINT
    uint16_t strom_ma;        // Effektivstrom gesamt (U14), RR_U16_UNGUELTIG = Sensor unplausibel
    uint16_t strom_mitte_mv;  // Gleichanteil am ADC-Pin von U14 in mV (Soll 0,6 × V5/2, etwa 1500 mV)
    uint32_t fluss_impulse;   // Zählerstand Durchfluss
    int32_t waage_roh;        // HX711 roh (INT32_MIN = keine)
    uint8_t hebel_roh;        // Rohpegel des Hebeleingangs (0 low, 1 high), vor der Polarität
    uint16_t leck_roh;        // Lecksensor als ADC-Rohwert (16 Bit), Bezug für leck_trocken
    // PID je Kessel (0 Kaffee, 1 Dampf): Anteile in 0,1 % (Summe, auf 0…100 % begrenzt, ergibt die Stellgröße)
    int16_t pid_p[2], pid_i[2], pid_d[2], pid_vor[2];
    // Selbstabstimmung (Relaisversuch): Fortschritt, solange at_kessel != 0
    uint8_t at_kessel;        // 0 = keine, 1 = Kaffeekessel, 2 = Dampfkessel
    uint8_t at_zyklus;        // gemessene volle Schwingungen (Ziel: RR_AT_ZYKLEN)
    uint16_t at_amplitude;    // 0,01 K: Mittel der gemessenen Schwingungen, vorher die laufende Halbschwingung
    uint16_t at_periode;      // 0,1 s: Mittel der gemessenen Perioden, 0 = noch keine
    uint16_t at_rest_s;       // s bis zur Zeitgrenze von RR_AT_MAX_S (Obergrenze der Restzeit)
    uint8_t es_phase;         // Phase im laufenden Einrichtungsschritt (0 = wartet auf die erste Eingabe; je Schritt in regel_protokoll.md)
} rr_roh_t;

#define RR_AT_ZYKLEN 3                     // gemessene Schwingungen der Selbstabstimmung
#define RR_AT_MAX_S (40u * 60u)            // Zeitgrenze der Selbstabstimmung

// Ereignisse der Anschlusseinrichtung (RR_EV_ANSCHLUSS, Feld a)
typedef enum {
    RR_AN_HEBEL_UNTEN = 1,    // "Hebel ist unten" gemerkt (b = Rohpegel)
    RR_AN_HEBEL_OBEN = 2,     // Polarität gelernt (b = Rohpegel oben, c = 1 low / 2 high)
    RR_AN_HEBEL_GLEICH = 3,   // abgelehnt: Rohpegel oben = unten (b = Rohpegel), Verdrahtung oder Hebel prüfen
    RR_AN_LECK_TROCKEN = 4,   // Trockenwert gespeichert (c = Rohwert)
    RR_AN_LECK_NICHT_SCHARF = 5,   // leck_an = 1 ohne leck_trocken: Überwachung nicht scharf (c = aktueller Rohwert)
} rr_anschluss_t;

typedef enum {
    RR_EV_ZUSTAND = 1,        // a = neu, b = alt
    RR_EV_FEHLER = 2,         // a = Nummer, b = 1 gesetzt / 0 quittiert, c = Messwert (z. B. 0,01 °C)
    RR_EV_BEZUG_START = 3,
    RR_EV_BEZUG_ENDE = 4,     // a = Dauer 0,1 s wie bezug_ds, b = 0,1 ml, c = 0,01 g
    RR_EV_FUELLEN = 5,        // a = Dauer ms
    RR_EV_EINRICHTUNG = 6,    // a = Schritt, b = rr_ergebnis_t, c = Ergebniswert (z. B. R25, B, mA)
    RR_EV_ABSTIMMUNG = 7,     // a = Kessel, b = Kp×1000, c = Ki×1000 (Kd folgt als EINST)
    RR_EV_ANSCHLUSS = 8,      // a = rr_anschluss_t, b = Hebel-Rohpegel (0/1), c = Leck-Rohwert bzw. gelernte Polarität
} rr_ereignis_art_t;

typedef struct {
    uint8_t art;
    uint32_t laufzeit_ms;
    int32_t a, b, c;
} rr_ereignis_t;

typedef struct {
    uint8_t auf_typ, auf_folge, ergebnis;
} rr_antwort_t;

typedef struct {
    uint16_t schluessel;
    int32_t wert, min, max;
    uint8_t ergebnis;         // auf Schreiben: rr_ergebnis_t
} rr_einst_wert_t;

// ------------------------------------------------------------------ Display an CN5 (geraet = 2)
// Das Display hängt am Mainboard. Der Kern bedient es selbst und reicht für den ESP durch: Werte (RR_ANZ_SCHREIBEN) in den VPs aus
// rr_anz_vp_erlaubt(), Tasten, die er nicht selbst verarbeitet (rr_anz_taste_esp()), und Seitenwechsel. Ohne ESP zeigt er statt
// dessen Seite RR_SEITE_OHNE_ESP. Der Kern quittiert jede Taste am Display selbst.
#define RR_ANZ_WORTE 32                    // je Nachricht
#define RR_SEITE_OHNE_ESP 39
#define RR_SEITE_UPDATE 88                 // „Software wird aktualisiert“: zeigt der Kern, bevor er in den Lader springt

typedef enum {
    RR_ANZ_DA = 1,            // Display (neu) da oder ESP neu verbunden: Der ESP schreibt alle seine Werte neu
    RR_ANZ_TASTE = 2,         // Taste für den ESP
    RR_ANZ_SEITE = 3,         // andere Seite, egal wer umgeschaltet hat
    RR_ANZ_WEG = 4,           // Display antwortet nicht mehr
} rr_anz_art_t;

typedef struct {
    uint8_t art;              // rr_anz_art_t
    uint8_t seite;            // Seite, die gerade steht
    uint16_t taste;           // Tastencode bei RR_ANZ_TASTE, sonst 0
} rr_anzeige_t;

// Roh-Modus (ab fw_version RR_ANZ_ROH_AB): Der ESP bespielt das Display an CN5 selbst neu, die Platine reicht nur Bytes durch.
// Alles für die ESP-Seite, auch Befehle und Puffer des T5: firmware/original/LIESMICH.md, „Display über den ESP bespielen“.
//   Beginn    jede RR_ANZ_ROH mit 1 … RR_ANZ_ROH_MAX Byte. Die Bytes gehen unverändert an CN5 (115200 8N1). Kopf 5A A5, Länge und CRC-16/MODBUS
//             baut der ESP, die Platine prüft und ergänzt nichts. Rahmengrenzen sind ihr egal
//   Quittung  jede bekommt RR_ANTWORT (auf_typ RR_ANZ_ROH, auf_folge). RR_OK: angenommen. RR_GRENZE: Puffer voll, nichts davon angenommen,
//             20 ms später dieselbe noch einmal. RR_FALSCHER_ZUSTAND: nicht Standby oder Fehler, oder ein Neustart läuft schon.
//             RR_FEHLER_AKTIV: F04, F05, F10 oder F11, dort steht „Netzstecker ziehen“. Mit den beiden letzten ist der Modus zu Ende
//   Antwort   alles, was das Display sendet, kommt als RR_ANZ_ROH_ANTWORT, höchstens 80 Byte je Nachricht. Es ist ein Strom: Ein Rahmen des
//             Displays kann auf mehrere Nachrichten verteilt sein, eine Nachricht mehrere enthalten
//   Ende      RR_ANZ_ROH ohne Nutzdaten, oder von selbst 4 bis 5 s nach der letzten RR_ANZ_ROH (RR_HERZ zählt nicht), bei Netz-Aus, bei den
//             vier Fehlern oben. Danach beschreibt der Kern das Display neu und meldet RR_ANZ_DA: Der ESP schreibt alle seine Werte neu
//   Solange   ist jeder Ausgang aus. RR_FL_ANZEIGE in STATUS ist 0. Befehle und RR_ANZ_SCHREIBEN bekommen RR_FALSCHER_ZUSTAND, nur
//             RR_B_NEUSTART und RR_B_BOOTLOADER gehen (vorher den Modus beenden). RR_HERZ läuft weiter wie immer
// RR_B_ANZEIGE_LICHT. arg = Helligkeit im Betrieb (1 … 63) | im Standby (1 … 63) << 8 | LED << 16.
// Die Status-LED (Klemme LAMP) blinkt der Kern selbst: 0 = aus, sonst an, solange (Zeit in 256 ms & (LED - 1)) == 0 ist
// Seit 1.12 dazu die Temperatureinheit am Display << 24: 0 = lassen, wie sie ist, RR_EINHEIT_C oder RR_EINHEIT_F. Den Tipp auf „°C °F“
// (Taste 7) setzt der Kern sofort um und meldet ihn dem ESP als RR_ANZ_TASTE: Der führt die Wahl, weil der Kern sie mit dem Strom vergisst
// Ältere Software übergeht die Bits
#define RR_EINHEIT_C 1
#define RR_EINHEIT_F 2
#define RR_TASTE_EINHEIT 7
#define RR_ANZ_LICHT_AB 0x0109             // ab dieser fw_version in HALLO_ANTWORT
#define RR_LICHT_VOLL 63
// RR_B_ANZEIGE_SCHONER: So viele Sekunden (60 … 3600) nach der letzten Bedienung fährt die Hauptseite je Sekunde eine Stufe
// dunkler, bis zur Stufe (1 … 63). Ist sie nicht dunkler als die im Betrieb, bleibt alles, wie es ist: RR_LICHT_VOLL schaltet also aus. Hell
// wird sie mit jeder Bedienung, jeder anderen Seite und jedem Fehler. Ist sie ganz dunkel, weckt die erste Berührung nur
#define RR_SCHONER_AB 0x0115               // ab dieser fw_version in HALLO_ANTWORT
#define RR_SCHONER_MIN 60
#define RR_SCHONER_MAX 3600
#define RR_SCHONER_AUS ((int32_t)RR_LICHT_VOLL << 16 | RR_SCHONER_MIN)
#define RR_LED_AUS 0
#define RR_LED_AN 1
#define RR_LED_SCHNELL 3                   // 0,5 s an, 0,5 s aus
#define RR_LED_BLINKT 5                    // 1 s an, 1 s aus
#define RR_LED_RUHIG 15                    // alle 4 s kurz (0,5 s) an

// Software vor RR_ANZ_ROH_AB antwortet auf RR_ANZ_ROH gar nicht.
#define RR_ANZ_ROH_AB 0x0108               // ab dieser fw_version in HALLO_ANTWORT
#define RR_ANZ_ROH_MAX 124                 // Rohbyte je RR_ANZ_ROH
#define RR_ANZ_ROH_S 5                     // so viele Sekunden ohne RR_ANZ_ROH beenden den Modus

// Kalender (VPs und Seiten aus Rockets Satz) und die eigenen Felder und Seiten des ESP.
// SDCC legt static inline als echten Code in jedes Modul, auch ungerufen: 17 x 125 Byte. Dort gibt es sie deshalb nur, wo vor dem
// Einbinden RR_ANZ_REGELN steht, und nur static: Mit inline stünde der Code an jeder Aufrufstelle und daneben noch einmal ungerufen.
#if !defined(__SDCC) || defined(RR_ANZ_REGELN)
#ifdef __SDCC
#define RR_ANZ_FN static
#else
#define RR_ANZ_FN static inline
#endif
RR_ANZ_FN bool rr_anz_vp_erlaubt(uint16_t vp, uint8_t n)
{
    return n >= 1 && n <= RR_ANZ_WORTE && ((vp >= 0x1107 && vp <= 0x1124 - n) || (vp >= 0x3000 && vp <= 0x4000 - n));
}
RR_ANZ_FN bool rr_anz_taste_esp(uint16_t t) { return (t >= 26 && t <= 46) || t >= 100; }
RR_ANZ_FN bool rr_anz_seite_esp(uint8_t s)
{
    return (s >= 8 && s <= 10) || (s >= 18 && s <= 21) || (s >= 24 && s <= 38) || s == 4;   // 4 = zurück ins Menü
}
#endif

// ------------------------------------------------------------------ Diagnose (geraet = 2)
typedef struct {
    uint8_t srs;              // SRS des letzten Starts, wie im Handbuch des MC9S08PA32A
    uint8_t grund;            // HAL_G_* des letzten sicheren Zustands seit Netz-Ein, 0 = keiner (firmware/original/hal/hal_konst.h)
    uint8_t abschaltungen;    // so oft war der sichere Zustand seit Netz-Ein
    uint8_t eeprom;           // Bit 0 Kopie A ungültig, Bit 1 Kopie B ungültig, Bit 2 Schreibfehler, Bit 3 takt_korrektur verworfen (läuft ohne)
    uint16_t fehler_esp;      // Empfangsfehler an CN4 (UART und Prüfsumme)
    uint16_t fehler_anzeige;  // dasselbe an CN5
    uint16_t anzeige_weg;     // so oft ist das Display verstummt
    uint16_t takt_max_us;     // längste Hauptschleife seit der letzten Abfrage
    uint16_t stapel_frei;     // nie benutzte Byte des Stapels
    uint8_t icstrm, ftrim;    // wirksamer Taktabgleich
    uint8_t lader;            // Version des Laders, 0 = keiner
    uint8_t fsec, fprot;      // Sperre und Schreibschutz, wie sie gerade gelten
    uint8_t uuid[8];          // Chipnummer
} rr_diag_t;

// ------------------------------------------------------------------ Lader im Chip (geraet = 2): neue Software über CN4
// Einstieg: RR_B_BOOTLOADER mit RR_BOOTLOADER_MAGIE im Standby oder im Zustand FEHLER, oder von selbst, wenn das Programm fehlt oder
// die Prüfsumme nicht stimmt. Im Lader sind alle Lasten aus. Er löscht oder überschreibt sich nie selbst und lässt das EEPROM stehen.
// Rahmen wie sonst. Ablauf: INFO, BEGINN, SCHREIBEN in aufsteigender Folge ohne Lücke, ABSCHLUSS, START. Gleiche Folge und gleicher
// Inhalt = Wiederholung: Der Lader antwortet noch einmal und schreibt nicht doppelt.
#define RR_LADER_BLOCK 128                 // Byte je SCHREIBEN (der letzte Block aufgefüllt mit FF), durch 8 teilbar

typedef enum {
    RR_L_INFO = 1,            // keine Daten
    RR_L_BEGINN = 2,          // u16 anfang, u16 laenge, u32 crc32 (IEEE), u16 version: macht das alte Programm ungültig
    RR_L_SCHREIBEN = 3,       // u16 adresse, RR_LADER_BLOCK Byte
    RR_L_ABSCHLUSS = 4,       // keine Daten: prüft das Ganze, macht es erst dann gültig
    RR_L_START = 5,           // keine Daten: startet das gültige Programm (Neustart des Chips)
    RR_L_LESEN = 6,           // u16 adresse, u8 n (≤ RR_LADER_BLOCK): die Antwort trägt die Bytes hinter den festen Feldern
} rr_lader_op_t;

typedef enum {
    RR_LZ_LEER = 0,           // kein gültiges Programm
    RR_LZ_EMPFANG = 1,        // zwischen BEGINN und ABSCHLUSS
    RR_LZ_GUELTIG = 2,        // Programm vollständig, Prüfsumme stimmt
} rr_lader_zustand_t;

typedef enum {
    RR_LG_NORMAL = 0,         // Startfenster oder vom ESP angefordert
    RR_LG_KEIN_PROGRAMM = 1,  // kein gültiges Programm
    RR_LG_STOERUNGEN = 2,     // nach zehn Störungen in Folge angehalten, das Programm startet nicht mehr von selbst
} rr_lader_grund_t;

typedef struct {
    uint8_t op;               // 0 = von selbst gesendet
    uint8_t ergebnis;         // rr_ergebnis_t; bei op = 0 der Grund, warum der Chip im Lader steht (rr_lader_grund_t)
    uint8_t zustand;          // rr_lader_zustand_t
    uint8_t version;          // des Laders
    uint8_t srs;              // Resetursache
    uint16_t anfang, ende;    // Bereich für das Programm, ende = erstes Byte dahinter
    uint16_t naechste;        // im Empfang: erwartete Adresse
    uint16_t prog_version;    // des gültigen Programms, sonst 0
    uint32_t prog_crc;        // CRC-32 dazu, wie bild_crc in HALLO_ANTWORT
    uint8_t uuid[8];          // Chipnummer
} rr_lader_antwort_t;
#define RR_LADER_FEST 25                   // Byte der festen Felder

// ------------------------------------------------------------------ Grundbausteine
uint16_t rr_crc16(const uint8_t *d, size_t n);
uint32_t rr_crc32(uint32_t crc, const uint8_t *d, size_t n);   // IEEE, Start 0 (intern ~)
size_t rr_cobs_kodieren(const uint8_t *ein, size_t n, uint8_t *aus);       // ohne Trennzeichen
size_t rr_cobs_dekodieren(const uint8_t *ein, size_t n, uint8_t *aus);     // 0 = Fehler

// Rahmen bauen: schreibt COBS-kodierten Rahmen inklusive abschließendem 0x00 nach aus (≥ RR_LEITUNG_MAX).
// Rückgabe Länge, 0 bei zu großer Nutzlast.
size_t rr_rahmen_bauen(uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n, uint8_t *aus);

// Empfänger: Byte für Byte füttern. Liefert true, wenn ein gültiger Rahmen vollständig ist.
typedef struct {
    uint8_t puffer[RR_LEITUNG_MAX];
    size_t n;
    bool ueberlauf;
    // Ergebnis des letzten gültigen Rahmens
    uint8_t version, typ, folge;
    uint8_t nutz[RR_NUTZ_MAX];
    size_t nutz_n;
    // Zähler
    uint32_t gut, crc_fehler, laengen_fehler, versions_fehler;
} rr_empfang_t;

void rr_empfang_init(rr_empfang_t *e);
bool rr_empfang_byte(rr_empfang_t *e, uint8_t b);

// ------------------------------------------------------------------ Packen / Entpacken
// Rückgabe: Länge der Nutzdaten (packen) bzw. true bei passender Länge (entpacken).
size_t rr_pack_hallo(uint16_t s3_version, uint8_t *nutz);
bool rr_unpack_hallo(const uint8_t *nutz, size_t n, uint16_t *s3_version);
size_t rr_pack_befehl(uint8_t befehl, int32_t arg, uint8_t *nutz);
bool rr_unpack_befehl(const uint8_t *nutz, size_t n, uint8_t *befehl, int32_t *arg);
size_t rr_pack_einst_lesen(uint16_t schluessel, uint8_t *nutz);
bool rr_unpack_einst_lesen(const uint8_t *nutz, size_t n, uint16_t *schluessel);
size_t rr_pack_einst_schreiben(uint16_t schluessel, int32_t wert, uint8_t *nutz);
bool rr_unpack_einst_schreiben(const uint8_t *nutz, size_t n, uint16_t *schluessel, int32_t *wert);

size_t rr_pack_hallo_antwort(const rr_hallo_antwort_t *h, uint8_t *nutz);
bool rr_unpack_hallo_antwort(const uint8_t *nutz, size_t n, rr_hallo_antwort_t *h);   // 10 Byte ohne, 11 Byte mit Kennung
const char *rr_geraet_text(int geraet);   // "ersatzplatine", "originalplatine", "nicht_genannt", sonst "unbekannt"
size_t rr_pack_status(const rr_status_t *s, uint8_t *nutz);
bool rr_unpack_status(const uint8_t *nutz, size_t n, rr_status_t *s);
size_t rr_pack_ereignis(const rr_ereignis_t *e, uint8_t *nutz);
bool rr_unpack_ereignis(const uint8_t *nutz, size_t n, rr_ereignis_t *e);
size_t rr_pack_antwort(const rr_antwort_t *a, uint8_t *nutz);
bool rr_unpack_antwort(const uint8_t *nutz, size_t n, rr_antwort_t *a);
size_t rr_pack_roh(const rr_roh_t *r, uint8_t *nutz);
bool rr_unpack_roh(const uint8_t *nutz, size_t n, rr_roh_t *r);
size_t rr_pack_einst_wert(const rr_einst_wert_t *w, uint8_t *nutz);
bool rr_unpack_einst_wert(const uint8_t *nutz, size_t n, rr_einst_wert_t *w);

size_t rr_pack_anz_schreiben(uint16_t vp, const uint16_t *wort, uint8_t n, uint8_t *nutz);
bool rr_unpack_anz_schreiben(const uint8_t *nutz, size_t len, uint16_t *vp, uint16_t *wort, uint8_t *n);
size_t rr_pack_anzeige(const rr_anzeige_t *a, uint8_t *nutz);
bool rr_unpack_anzeige(const uint8_t *nutz, size_t n, rr_anzeige_t *a);
size_t rr_pack_diag(const rr_diag_t *d, uint8_t *nutz);
bool rr_unpack_diag(const uint8_t *nutz, size_t n, rr_diag_t *d);
size_t rr_pack_lader_antwort(const rr_lader_antwort_t *a, uint8_t *nutz);   // feste Felder; Daten von LESEN hängt der Lader dahinter
bool rr_unpack_lader_antwort(const uint8_t *nutz, size_t n, rr_lader_antwort_t *a, size_t *daten_ab);

// ------------------------------------------------------------------ Einstellungsliste
typedef struct {
    const char *name;
    int32_t min, max, werk;
    const char *einheit;
    bool sicher;              // nur im Standby/Einrichtung änderbar
} rr_einst_info_t;
const rr_einst_info_t *rr_einst_info(uint16_t schluessel);   // NULL = unbekannt
int rr_einst_suchen(const char *name);                        // -1 = unbekannt

// Texte (Deutsch) für Fehler, Zustände, Einrichtungsschritte
const char *rr_fehler_text(int nr);
const char *rr_zustand_text(int z);
const char *rr_schritt_text(int s);

#ifdef __cplusplus
}
#endif
