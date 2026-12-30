// Plattform von N (ESP32-S3): gemeinsame Teile von main.cpp, leitung.c, web.c, geraet.c und matter_n.cpp.
//
// Sperren: Der Kern hat keine eigene Sperre. Jeder Aufruf in den Kern läuft unter np_sperren().
// Reihenfolge, damit nichts verklemmt: Wer die CHIP-Sperre hält (Matter-Faden), darf die Kern-Sperre
// nehmen. Umgekehrt nie: Unter der Kern-Sperre wird Matter nur über ScheduleWork angestoßen.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "n_kern.h"
#include "n_brauen.h"
#include "n_waage_zwei.h"

#ifdef __cplusplus
extern "C" {
#endif

extern n_kern_t *g_kern;

void np_sperren(void);
bool np_versuchen(void);   // ohne zu warten; true = gesperrt, dann np_freigeben()
void np_freigeben(void);
// Wanduhr in ms (Epoche). Nur unter der Sperre: meldet einen Sprung der Uhr (erste NTP-Zeit) an den Kern,
// bevor ein Zeitstempel mit der neuen Zeit hineingeht.
int64_t np_ms(void);

// ------------------------------------------------------------------ Leitung
void leitung_start(void);
uint32_t leitung_bytes(n_richtung_t r);   // empfangene Bytes seit dem Start
bool leitung_versorgt(void);              // Brücke: Strom von der Maschine (sonst nur USB, Leitungen offen)
void leitung_zaehler(uint32_t *gesendet, uint32_t *unterdrueckt);   // Antworten an die Maschine
bool leitung_taste(uint16_t code, uint16_t seite, bool lokal);      // Taste: Emulation bzw. Durchreichen
// Sendeweg für die Absichten (vor n_kern_neu in n_plattform_t eintragen): nur Brücke mit eigenem DWIN und
// Sendefreigabe, sonst leer (ausfuehren NULL). Tastenfolgen über n_tasten.c.
n_sendeweg_t leitung_sendeweg(void);
// Brücke: Zähler für /api/v1/system → leitung.bruecke (unter der Kern-Sperre aufrufen). Andere Betriebsarten: nichts.
void leitung_bruecke_info(n_system_info_t *info);
// Trägerplatine: Einstellung „platine.software“ (nsw_wahl_t aus n_kern_platine_wahl) an die Aufgabe der Leitung geben.
// Andere Boards: nichts.
void leitung_platine_wahl(int wahl);
// Trägerplatine an CN4: Update der Hauptplatine über den Lader im Chip, nur unter der Kern-Sperre benutzen. NULL = anderes Board
struct nla *leitung_lader(void);
struct ndp *leitung_display_roh(void);    // großes Display bespielen, NULL = nicht an CN4 (main/anzeige_roh.c)
struct nspr *leitung_sprache(void);       // Sprache am großen Display, NULL = nicht an CN4 (n_sprache.h)
struct n_regel;
struct nspr *sprache_starten(struct n_kern *k, struct n_regel *r, struct ndp *d);   // main/sprache.c, unter der Kern-Sperre
void dwin_start(void);                    // Brücke: UART2 zum eigenen DWIN (dwin.c, Logik in n_dwin.c)
uint32_t dwin_bytes(void);                // vom DWIN empfangene Bytes

// ------------------------------------------------------------------ Regelrechner der Ersatzplatine (regel.c)
// (Die eigene Software der Originalplatine hängt an der Leitung zur Maschine: leitung.c)
// regel_vorbereiten VOR n_kern_neu (trägt den Sendeweg in pf ein), regel_start NACH n_kern_neu (UART, Aufgabe, Anbindung)
void regel_vorbereiten(n_plattform_t *pf);
void regel_start(n_kern_t *k);
uint32_t regel_bytes(void);       // empfangene Bytes seit dem Start
bool regel_verbunden(void);       // gültige Rahmen vom STM32 in den letzten Sekunden
// Auch Trägerplatine. Auftrag der letzten REST-Anfrage abwarten (ohne Kern-Sperre aufrufen). 0 = noch nicht fertig, sonst HTTP-Status
int regel_job_abwarten(n_kern_t *k, uint32_t job, n_json_t *aus);

// ------------------------------------------------------------------ Daten über Neustarts (daten_flash.c)
// Flash-Bereich ohne Partition für Bezüge, Aufheizungen, Tage und Verlauf; prüft Chipgröße und Partitionen
void daten_flash_einrichten(n_plattform_t *pf, uint32_t adr, uint32_t groesse);

// ------------------------------------------------------------------ Web
void web_start(void);
int web_sse_anzahl(void);
void web_ereignis(const char *art, char *daten);   // übernimmt daten (free)
// Platz für ein großes Ereignis (den Zustand, rund 8,5 KB): Speicher über der Reserve und nichts mehr in der
// Warteschlange. Vor dem Kopieren fragen, sonst liegen bei langsamer Verbindung mehrere Kopien im Speicher.
bool web_ereignis_platz(void);
// Wie httpd_req_recv, wartet aber höchstens rund 20 s auf das nächste Byte: Der Webserver bedient alle Anfragen nacheinander,
// eine abgerissene Verbindung hielte ihn sonst für immer auf. ≤ 0 = Übertragung abgebrochen
struct httpd_req;
int web_empfangen(struct httpd_req *req, char *ziel, size_t n);
void anzeige_roh_web(void *server);   // Display bespielen: meldet /api/v1/platine/anzeige/roh an
// Vor jeder Anfrage an die API. false = schon abgelehnt (403 fremde Webseite, 401 Kennwort nötig), dann nur noch ESP_OK zurückgeben
typedef enum { WEB_NACH_WEG, WEB_BEDIENEN, WEB_EINRICHTEN } web_recht_t;   // nach n_zugang.h, für jeden im WLAN, nur angemeldet
bool web_erlaubt(struct httpd_req *req, web_recht_t recht);
// Freiwilliges Kennwort (zugang.c)
void zugang_start(void);                      // vor web_start
void zugang_web(void *server);
bool zugang_frei(const char *methode, const char *pfad);
bool zugang_angemeldet(struct httpd_req *req);
bool zugang_hebel(bool standby, bool oben);   // aus dem Takt; true = Kennwort über den Brühhebel gelöscht
bool web_platine_belegt(void);   // Hauptplatine oder ein Display werden gerade bespielt: jetzt nicht neu starten
const char *web_belegt_grund(void);   // dasselbe mit dem Vorgang als Text, NULL = frei
bool web_laeuft(void);           // der Webserver ist gestartet

// ------------------------------------------------------------------ Kaffeemühle an einer Steckdose (muehle.c, Automat n_muehle.c)
void muehle_start(void);                      // nach matter_n_start, vor web_start (meldet dort /api/v1/muehle an)
uint8_t muehle_anzeige_stand(void *ctx);      // für das Display (nanz_kern_muehle), warten nie auf das Netz
void muehle_anzeige_taste(void *ctx);
uint8_t muehle_matter_stand(void);            // nmu_matter
bool muehle_matter_schalten(bool an);         // aus Apple Home und anderen, wie ein Tipp in der App. false = keine Steckdose eingerichtet
bool muehle_anlernen_laeuft(void);            // der ESP verlässt gleich das WLAN oder ist gerade fort (muehle_anlernen.c)

// ------------------------------------------------------------------ Funkwaage (waage_ws.c, Verbindung n_waage_ws.c, Rechnung n_waage.c)
void waage_anzeige_schalten(void *ctx, bool an);   // Taste am Display (nanz_kern_waage), wartet nie auf das Netz
void waage_start(void);                       // nach matter_n_start, vor web_start (meldet dort /api/v1/waage an)
void waage_zwei_stand(void *ctx, nwz_stand_t *a);     // für die Seite „Dosis“ am Display (nanz_kern_dosis), warten nie auf Netz oder Flash
uint8_t waage_zwei_wunsch(void *ctx, uint8_t was);
void waage_zwei_siebe(void *ctx, nbr_siebe_t *l);     // die Siebträger mit ihren Leergewichten
void waage_zwei_merken(void *ctx, int32_t leer_cg);  // ein neuer, gerade leer gewogen
void waage_zwei_takt(void);                   // aus dem Takt von main.cpp: schreibt ein am Display gewogenes Leergewicht ins Flash
void waage_name_takt(void);                   // ebenso: gibt einen neuen Namen an die Waage selbst weiter (waage_name.c)
void waage_zwei_start(void);                  // zweite Waage für das Kaffeemehl (waage_zwei.c), nach waage_start: /api/v1/waage/dosis

// ------------------------------------------------------------------ Selbstüberwachung (wache.c, Rechnung n_wache.c)
typedef enum { WACHE_SPEICHER, WACHE_EINSTELLUNGEN, WACHE_LEITUNG, WACHE_ABLAGE, WACHE_AUFSPIELEN, WACHE_MATTER, WACHE_WEB, WACHE_BETRIEB,
               WACHE_LEITUNG_STEHT, WACHE_MATTER_STEHT } wache_schritt_t;
void wache_start(void);                  // als Erstes in app_main
void wache_schritt(wache_schritt_t s);   // was gerade läuft, übersteht den Reset
const char *wache_hing(void);            // letzter Schritt vor dem Reset, NULL nach dem Einschalten
bool absturz_text(char *grund, size_t gp, char *kette, size_t kp);   // absturz.c: einmal beim Start, true = der letzte Lauf endete mit einem Absturz
void wache_puls(int teil);               // NWA_LEITUNG, NWA_MATTER: aus der Aufgabe selbst
void wache_takt(void);                   // aus der Taktaufgabe, höchstens 30 s auseinander

// ------------------------------------------------------------------ Gerät
char *geraet_einstellungen_lesen(void);             // malloc, NULL = keine
void geraet_einstellungen_speichern(void *ctx, const char *json);
void geraet_system_info(void *ctx, n_system_info_t *info);
bool geraet_wlan_ok(void);                          // im WLAN mit IP (ohne Kern-Sperre, für das DWIN)
bool geraet_ntp_ok(void);                           // Uhr gestellt (Netz, von Hand oder Handy)
bool geraet_sntp_ok(void);                          // Uhr aus dem Netz: nur die darf an fremde Geräte
// Uhr für den Kern (n_plattform_t, n_uhr.h)
void geraet_uhr_quelle(void *ctx, bool manuell);
void geraet_uhr_stellen(void *ctx, int64_t ms);
void geraet_uhr_zone(void *ctx, const char *posix);
void geraet_start(void);                            // LED und Taste
void geraet_sntp_start(void);
// Ersatzplatine: Unterbodenlicht, Summer, Mini-Display (geraete_hw.c, Logik n_geraete.c); nach dem Kern aufrufen, auf anderen Boards leer
void geraete_hw_start(void);
// Aus dem Takt unter der Kern-Sperre: Taste auswerten (Codes freigeben, Boot-Schutz zurücksetzen)
void geraet_taste_schritt(int64_t ms);
typedef struct {
    bool bootschutz, codes_frei, identify, gekoppelt, wlan, hotspot, leitung;
    bool dunkel;   // Ersatzplatine: Standby oder Netzschalter aus (n_kern_ruhe_dunkel), Zustands-LED aus
    uint8_t maschine;   // Ersatzplatine: NG_M_* (n_geraete_maschine), NG_M_KEINE = kein STATUS; sonst immer 0
} geraet_lage_t;
void geraet_led_schritt(const geraet_lage_t *l);    // ohne Kern-Sperre
bool geraet_codes_frei(void);

// ------------------------------------------------------------------ Matter
void matter_n_start(void);
void matter_n_werte_lesen(void);      // unter der Kern-Sperre
void matter_n_muehle(void);           // Endpunkt „Mühle“ an die Steckdose angleichen, zuerst gleich nach muehle_start
void matter_n_werte_melden(void);     // ohne Kern-Sperre (nimmt die CHIP-Sperre)
int matter_n_zuruecksetzen(void *ctx);
int matter_n_kopplung_starten(void *ctx); // Kopplungsfenster aus der Oberfläche, auch gekoppelt
int matter_n_wlan_setzen(void *ctx, const char *ssid, const char *passwort); // Heim-WLAN aus der Oberfläche
int matter_n_wlan_netze(void *ctx, bool suchen, n_json_t *aus);             // WLAN-Suche für die Oberfläche
void matter_n_hotspot_takt(void);                                           // Hotspot, Bluetooth und Stromsparen nachführen (alle 5 s)
bool matter_n_funk(bool bt_soll_aus, bool ruhe);                            // Regel funk.bluetooth und Standby. true = braucht einen Neustart
void matter_n_wlan_oeffnen(void *ctx);                                      // eigenes WLAN 15 min öffnen (n_kern_wlan_oeffnen)
bool matter_n_wlan_schluessel(void *ctx, char *puffer, size_t n);           // nur, solange es mit Schlüssel läuft
bool web_ueber_eigenes_wlan(void);                                          // die laufende Anfrage kam über das eigene WLAN
void matter_n_kopplungsfenster(void); // Kopplungsfenster öffnen, wenn ungekoppelt (Takt alle 30 s, BOOT-Taste)
int matter_n_fabrics(void);
bool matter_n_identify(void);
bool matter_n_hotspot(void);

#ifdef __cplusplus
}
#endif
