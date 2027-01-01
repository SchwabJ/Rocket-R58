// WebSocket zur Funkwaage, ohne Netz und ohne Hardware: Handschlag, Rahmen, JSON, was wann geschickt wird. Der Socket steckt in
// main/waage_tcp.c, Suche und Einrichtung in main/waage_ws.c. Kein Heap, jede Länge begrenzt: Die Gegenstelle darf alles schicken.
//
// Zwei Sprachen, beide ws://<Adresse>/snapshot:
//   Fassung 1   {"grams":38.2,"ms":123456,"nr":812,"ok":true}, ohne Gewicht "grams":null,"ok":false,"grund":"aus". Befehle tare, an, aus, info
//   HDS         {"grams":25.66,"ms":12345}, eigene Umsetzung nach der Beschreibung der Schnittstelle. Befehle tare, rate 10k, soft_sleep on/off
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "n_waage.h"
#include "n_waage_kern.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NWW_TEXT_MAX 512              // längere Nachrichten werden überlesen
#define NWW_KOPF_MAX 1024             // Antwort auf den Handschlag
#define NWW_AUS_MAX 384

// ------------------------------------------------------------------ JSON einer Nachricht
typedef struct {
    bool grams_da;                    // Feld vorhanden, auch null
    bool gewicht;                     // … mit brauchbarer Zahl
    int32_t cg;
    bool ms_da, nr_da, start_da, ok_da, ok;
    uint32_t ms, nr, start;
    int8_t neustart;                  // −1 = fehlt
    int32_t rest_s;                   // −1 = fehlt
    int32_t rssi;                     // 0 = fehlt
    char type[12], cmd[12], grund[16], modell[24], fassung[12];
} nww_satz_t;
bool nww_lesen(const char *text, size_t n, nww_satz_t *s);   // false = kein flaches JSON-Objekt oder unmögliche Zahlen

// ------------------------------------------------------------------ Verbindung
typedef enum { NWW_FORM_UNBEKANNT, NWW_FORM_1, NWW_FORM_HDS, NWW_FORM_FUNK } nww_form_t;   // FUNK: Direktfunk, n_waage_now.h
typedef enum { NWW_GEWICHT, NWW_TARA, NWW_AN } nww_art_t;
typedef struct {
    nww_art_t art;
    int64_t ms;                       // Empfang
    nwg_probe_t probe;                // NWW_GEWICHT
    int neustart, rest_s;             // NWW_AN
    bool sprung;                      // NWW_TARA: am Gewicht erkannt, die nächste Meldung ist der erste Wert danach
} nww_meldung_t;
typedef enum { NWW_W_KEINER, NWW_W_TARA, NWW_W_AN, NWW_W_AUS } nww_wunsch_t;

#define NWW_MELDUNGEN 16
typedef struct {
    // bleibt über Verbindungen
    nww_form_t form;
    uint32_t start, nr, ms, info_start;
    bool da, info_da;
    nwk_maschine_t m;                 // letzte bekannte Lage
    bool m_da, m_weg;                 // m_weg: Hauptplatine gerade nicht zu hören, m ist von vorher
    bool an_offen, aus_offen;
    bool tara_offen;                  // Direktfunk: Der Hebel tariert, wenn sie schon an ist und nicht null zeigt
    int64_t tara_ab;
    bool hebel_mit;                   // sie ist beim Bezug an, vom Hebel oder von Hand: Danach geht sie wieder aus
    bool hebel_offen;                 // der Hebel war oben, noch keine Frist danach
    bool frist;                       // nach dem Bezug: ab frist_ab zählt aus_nach_min, dann einmal „aus“
    int64_t frist_ab;
    bool schlaeft;                    // HDS: ausgeschaltet. Sie meldet das nicht und schickt dann vielleicht nur nichts
    nww_wunsch_t wunsch;              // aus der App
    char modell[24], fassung[12];
    int8_t rssi;
    uint32_t (*zufall)(void);
    nww_meldung_t meldung[NWW_MELDUNGEN];   // für den Kern; ist es voll, fällt das älteste Gewicht weg
    uint8_t m_n;
    uint32_t werte, verworfen;        // seit dem Start, für die Diagnose
    // je Verbindung
    bool offen;                       // Handschlag fertig
    bool schluss;                     // Gegenseite schließt
    const char *fehler;               // NULL = in Ordnung
    int64_t seit, gehoert, gefragt, gewicht_ms;
    bool wiegt;                       // das letzte Gewicht (gewicht_ms) galt, sie ist also an
    int64_t wiegt_ms;                 // … seit
    bool info_gefragt, rate_gefragt;
    char kopf[NWW_KOPF_MAX];
    uint16_t kopf_n;
    uint8_t rk[14], rk_n;             // Kopf des Rahmens
    uint64_t rest;                    // offene Nutzbytes des Rahmens
    uint8_t op;                       // laufender Rahmen
    bool ende, im_rahmen, in_text, zu_lang;
    uint8_t steuer[125], steuer_n;
    char text[NWW_TEXT_MAX];
    uint16_t text_n;
    uint8_t aus[NWW_AUS_MAX];         // zu sendende Bytes
    uint16_t aus_n;
    // Direktfunk: Befehl für n_waage_now.c (NWP_TARE, NWP_AN, NWP_AUS), 0 = keiner
    uint8_t funk_cmd;
    bool tara_null;                   // … sie zeigte beim Drücken schon null: Dann gibt es keinen Sprung
    int64_t funk_bis;                 // danach nicht mehr abholen, 0 = immer
    bool wert_ok;                     // letzter Wert: ein Gewicht
    int32_t wert_cg;
    int64_t wert_ms;                  // … und wann das letzte Gewicht kam
    int64_t tara_bis;                 // „angenommen“ heißt nur Taste gedrückt: bis dahin auf die Null warten, 0 = nicht
} nww_t;

void nww_init(nww_t *w, uint32_t (*zufall)(void));
void nww_neue_waage(nww_t *w, nww_form_t form);   // andere Waage eingerichtet: Kennungen vergessen. form, wenn schon bekannt: Eine schlafende HDS schickt vielleicht nichts
void nww_verbunden(nww_t *w, int64_t ms, const char *host);   // Socket steht: Handschlag in den Ausgang
bool nww_rein(nww_t *w, int64_t ms, const uint8_t *d, size_t n);   // false = Verbindung schließen, Grund in w->fehler
void nww_maschine(nww_t *w, int64_t ms, const nwk_maschine_t *m);   // auch ohne Verbindung aufrufen: Hebel, Standby und Frist
bool nww_takt(nww_t *w, int64_t ms);  // Fristen und Befehle, false = schließen
void nww_gesendet(nww_t *w, size_t n);   // so viele Bytes aus w->aus sind weg
bool nww_meldung(nww_t *w, nww_meldung_t *m);   // älteste abholen
void nww_getrennt(nww_t *w);

// Direktfunk: dieselben Regeln, aber fertige Werte statt Rahmen. Das erste Gewicht stellt die Verbindung her, Stille beendet sie (nww_takt).
// p->start ist hier die Kennung der Waage. Doppeltes und Überholtes hat n_waage_now.c schon verworfen
void nww_funk_gewicht(nww_t *w, int64_t ms, const nwg_probe_t *p);
void nww_funk_antwort(nww_t *w, int64_t ms, uint8_t cmd, bool angenommen);

// Wechselt ihr Akkuzeichen, meldet eine Waage 5 s lang „lädt“, auch direkt nach dem Einschalten: So lange wartet die Frage
#define NWW_AKKU_RUHE_MS 8000
bool nww_akku_ruhe(const nww_t *w, int64_t ms);
bool nww_akku_frei(const nww_t *w, int64_t ms, const nwk_maschine_t *m);   // jetzt nach dem Akku fragen: Sie wiegt, und es läuft kein Bezug
int nww_pause(const nwk_maschine_t *m, int fehlschlaege);   // ms bis zum nächsten Versuch, gibt nie auf
// Der in der App vergebene Name an der Waage selbst: gekürzt, ohne Leerzeichen am Rand, und die Adresse ohne „.local“, die sie daraus macht
#define NWW_GERAETENAME 25            // die Waage nimmt 1 bis 24 Byte
#define NWW_NETZNAME 40
void nww_geraetename(char z[NWW_GERAETENAME], const char *name);
void nww_netzname(char z[NWW_NETZNAME], const char *geraet);
void nww_name(char *z, size_t max, const char *name);   // Name aus dem Netz: nur gültiges UTF-8 ohne Steuerzeichen, gekürzt

#ifdef __cplusplus
}
#endif
