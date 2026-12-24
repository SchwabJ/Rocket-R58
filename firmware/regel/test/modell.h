// Zwei-Kessel-Modell der R58 für die Host-Tests des Regelkerns. Testwerte, keine Hardwarefakten:
// Aufheizraten wie an der Maschine,
// Verluste, Verzögerungen, Ströme und Füllmengen sind plausible Annahmen nur für den Test.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "rk_kern.h"

// Testwerte, keine Hardwarefakten: Rohwert des trockenen Lecksensors und Polarität, mit denen die Tests einstellen
#define MODELL_LECK_TROCKEN 40000
#define MODELL_HEBEL_OBEN_PEGEL 2

typedef struct {
    double tw[2], q[2], ts[2];      // Wasser, gefilterter Wärmestrom (K/s), Fühler
    double rate100[2];              // K/s bei 100 % und kaltem Kessel
    double verlust[2];              // 1/s gegen Umgebung
    double tau_heiz, tau_fuehler;   // s
    double t_umg, t_zulauf;
    double bezug_ml_s;              // Durchfluss beim Bezug: mit Kaffee etwa 2, ohne ein Vielfaches (Werk 2)
    double pegel;                   // Dampfkessel in l (Sonde nass ab 1,0 l)
    double pegel_voll;              // Sicherheitsgrenze des Modells
    double t_siede;                 // Siedepunkt am Ort
    bool hahn_offen;                // Dampfhahn
    bool hebel;
    double r25, b;                  // Kennlinie der eingebauten NTC (Test)
    // Fehler zum Einspeisen
    bool heizung_defekt[2], ssr_klebt[2], ntc_offen[2], ntc_kurz[2];
    bool frei_klebt, frei_fehlt, sonde_tot, strom_ok;
    double i_k, i_d, i_grund, i_pumpe;   // A
    double leck_promille, t_platine;
    // Netzseite: Netzschalter, Hauptrelais K6 (folgt der Ansteuerung nach einem Takt, nur mit 5V_FREI), Rücklesen
    bool schalter;                 // Originalschalter ein (Werk des Modells: ein)
    bool hr_zu;                    // L-Kontakt geschlossen
    bool hr_defekt, hr_klebt;      // zieht nicht an / L-Kontakt verschweißt
    bool f3_aus;                   // Hauptsicherung ausgelöst: keine Spannung hinter dem Relais
    bool rueck_defekt;             // Optokoppler Rücklesen meldet nie Spannung
    double i_ohne_hr;              // A, die trotz offenem Hauptrelais durch U14 fließen (Fehler einspeisen)
    // Optokoppler U22/U23: ein Low-Puls je Netzperiode, abgetastet je ms wie im TIM15-Interrupt (hal_adc.c). Testwerte.
    double netz_hz;                // Netzfrequenz (Werk des Modells 50)
    double netz_phase_ms;          // Lage der Pulse gegen die Modellzeit
    double netz_puls_ms;           // Pulslänge low (Werk 8 ms)
    bool netz_lese_zittern;        // Hauptschleife liest ±1 ms versetzt: 9, 10 oder 11 abgetastete ms je Takt
    int32_t netz_lese_alt;         // Zeitpunkt des letzten Lesens (ms Modellzeit)
    uint16_t netz_abtast_n;        // wie hal_adc.c: abgetastete ms, Zähler, Abtaststand der letzten Flanke
    uint16_t netz_abtast_alt;
    uint8_t netz_pins;             // Bit 0 PF0, Bit 1 PF1; 1 = high
    uint8_t netz_zaehler[2], netz_zaehler_alt[2];
    uint16_t netz_flanke_bei[2];
    double zeit_ms;
    double letzte_last_ms;         // zuletzt eine Last (SSR, K1–K3) angesteuert
    int last_ohne_hr;              // Takte mit Last, obwohl der Kontakt offen war (Reihenfolge verletzt)
    int hr_auf_unter_last;         // Hauptrelais öffnete weniger als 25 ms nach der letzten Last
    int hr_zu_unter_last;          // Hauptrelais schloss, während eine Last angesteuert war
    int hr_schaltungen;
    double frei_mv;
    uint32_t fluss;
    double fluss_rest;
    double flash_ms;               // >0: HAL schreibt gerade
    double rauschen;               // relatives Messrauschen auf R (gleichverteilt ±)
    uint32_t zufall;
    // Mitschrift
    uint32_t ssr_wechsel[2];
    bool ssr_alt[2];
    double tmax[2];
    bool beide_ssr_gesehen;
    double imax;
    uint32_t pumpe_ms;
} modell_t;

void modell_init(modell_t *m, double t_start);
void modell_eingang(modell_t *m, rk_eingang_t *e, uint32_t jetzt);
void modell_schritt(modell_t *m, const rk_ausgang_t *a, double dt);
double modell_strom(const modell_t *m, const rk_ausgang_t *a);
