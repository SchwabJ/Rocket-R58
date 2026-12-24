// Prüfstand: Kern + Zwei-Kessel-Modell aus firmware/regel/test/modell.c (unverändert mitübersetzt) + ESP-Seite aus
// firmware/gemeinsam/rr_protokoll.c + EEPROM. Der Kern ist ein einziger globaler Zustand, also läuft immer nur ein sim_t.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "modell.h"
#include "or_intern.h"

#define EV_MAX_SIM 400
typedef struct {
    modell_t m;
    int mini_n;                      // Bytes für den Shot-Timer
    uint8_t mini;
    uint32_t jetzt;
    uint8_t aus;
    bool s3;                       // ESP sendet HERZ alle 200 ms
    bool zeit_steht;               // Zeitgeber der HAL tot
    // Eingriffe in die Eingänge
    int sonde_zwang;               // -1 = Modell, sonst rr_sonde_t
    double flatter_s;              // > 0: Sonde wechselt mit dieser Periode zwischen nass (2,5 s) und trocken
    int tank;                      // rr_sonde_t
    int adc_zwang[2];              // -1 = Modell
    // EEPROM
    uint8_t ee[256];
    int ee_warte;
    bool tausch;                   // Stecker der beiden Fühler vertauscht
    // Eingriffe in das Modell
    double lose_tau[2];            // > 0: Fühler hat sich vom Kessel gelöst und geht mit dieser Zeitkonstante auf lose_t
    double lose_t[2];
    double dampf_gs;               // Dampfentnahme in g/s bei 122 °C, darunter weniger (Druck im Kessel)
    double zapf_ml_s;              // Servicehahn offen: so viel Wasser läuft aus dem Dampfkessel
    double fuell_ml_s;             // > 0: Füllrate, sonst die 25 ml/s aus modell.c
    double ventil_auf;             // > 0: Sicherheitsventil hält den Dampfkessel auf dieser Temperatur und lässt Wasser ab
    double kopplung;               // 1/s: der Dampfkessel wärmt den Kaffeekessel mit
    // An der Maschine gemessen (10 s Kaffeeheizung ab 24 °C): Der Fühler merkt erst nach 8 s etwas, steigt dann neben der
    // Heizung bis 1,4 K/s und fällt wieder. Gemischt bleiben 5,5 K. nah_g > 0 schaltet das ein: K/s Vorsprung bei voller Heizung
    double nah_g, nah_tau, nah[2];
    float nah_spur[2][800];
    uint16_t nah_i;
    // Die kalte Brühgruppe zieht Wärme aus dem Kaffeekessel, bis sie selbst warm ist: K/s je K Unterschied, wie viel schneller sie sich
    // dabei ändert als der Kessel, ihr eigener Verlust in 1/s. 0 = ohne (Werte: sim_gemessen())
    double gruppe_g, gruppe_r, gruppe_v, gruppe_t;
    bool ee_defekt, ee_stumm;
    int ee_zelle;                  // dieses Wort nimmt nichts mehr an, 0 = alle heil
    long ee_schreib;               // geschriebene Wörter
    long ee_strom_weg;             // nach so vielen Wörtern fällt der Strom aus (-1 = nie)
    bool ee_halb;                  // das Wort, bei dem der Strom ausfällt, wird halb geschrieben
    // Empfang auf der ESP-Seite
    rr_empfang_t rx;
    uint8_t roh[RR_LEITUNG_MAX];
    size_t roh_n;
    rr_status_t st;
    long st_n, rahmen_falsch, bytes;
    uint32_t st_zeit, st_luecke;
    rr_hallo_antwort_t ha;
    size_t ha_laenge;
    int ha_n;
    rr_antwort_t ant;
    int ant_n;
    rr_einst_wert_t ew;
    int ew_n;
    rr_roh_t r;
    int r_n;
    rr_anzeige_t anz[EV_MAX_SIM];  // RR_ANZEIGE der Reihe nach
    int anz_n;
    uint8_t zurueck[8192];           // Bytes aus RR_ANZ_ROH_ANTWORT der Reihe nach
    size_t zurueck_n;
    rr_diag_t diag;
    int diag_n;
    rr_ereignis_t ev[EV_MAX_SIM];
    int ev_n;
    uint8_t folge, befehl_folge;
    // Prüfgrößen
    long inv;                      // verletzte Invarianten
    const char *inv_text;
    uint8_t heiz_vor;              // zuletzt eingeschaltete Heizung
    uint32_t heiz_pause;           // Schritte ohne Heizung seitdem
    uint32_t beide_ab, beide_zu;   // beide Heizungen zugleich: Beginn und letzter Takt dieser Strecke (Lücken unter 1,5 s zählen dazu)
    long beide_n;                  // Takte mit beiden zugleich
    long wd_fehlt;                 // Takte ohne Watchdog-Freigabe
    uint32_t pumpe_ms, evc_ms;
} sim_t;
// Heizleistung gegen das Modell. Gemessen sind 0,37 und 0,17 K/s, während beide Kessel im Wechsel heizten, also mit
// etwa halber Leistung; der Kaffeekessel allein kam auf 0,55 K/s. Die volle Leistung liegt darum zwischen 1 und 2, belegt ist sie nicht:
// Die Wächter müssen mit beidem zurechtkommen
extern double sim_leistung;
extern sim_t S;
extern void (*sim_anzeige)(void);     // Gegenüber an der Leitung zum Display, NULL = nichts angesteckt

extern void (*sim_kessel)(uint8_t a, double dt);   // eigenes Kesselmodell (bezug_test.c): setzt S.m.tw und S.m.ts nach dem Schritt, NULL = keins

void sim_neu(double t_kaffee, double t_dampf, double pegel);        // Modell und EEPROM neu, Kern noch nicht gestartet
void sim_nah(double g);                                             // wie an der Maschine: vor sim_start(), siehe nah_g
void sim_gemessen(void);            // die Kessel, wie sie am 24.12.2026 an der Maschine liefen, nach sim_neu() aufrufen
void sim_start(uint8_t ursache);                                    // or_init() mit dem vorhandenen EEPROM
void sim_schritt(void);
void sim(double s);
void eingaenge_fuer_spur(void);                                     // or_ein aus dem Modell füllen
void spur_modell(uint8_t aus);                                      // Modell und Zeit einen Takt weiter
void ee_einst(uint16_t schluessel, int32_t wert);                   // Einstellung vor dem Start ins EEPROM legen
void s3_senden(uint8_t typ, const uint8_t *nutz, size_t n);
int befehl(uint8_t b, int32_t arg);                                 // -1 = keine Antwort
int anz_schreiben(uint16_t vp, const uint16_t *wort, uint8_t n);     // RR_ANZ_SCHREIBEN, -1 = keine Antwort
int einst(uint16_t s, int32_t wert);                                // schreiben, -1 = keine Antwort
bool einst_lesen(uint16_t s);                                       // Ergebnis in S.ew
bool verriegelt(int nr);
int ereignisse(uint8_t art);
const rr_ereignis_t *letztes(uint8_t art);
#define SIM_BIS(bed, sek)                                                                                        \
    ({ bool ok_ = false; uint32_t ende_ = S.jetzt + (uint32_t)((sek) * 1000);                                    \
       while (!(ok_ = (bed)) && (int32_t)(S.jetzt - ende_) < 0) sim_schritt(); ok_; })
