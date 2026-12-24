// Datenvertrag (protokoll/erzeugt/protokoll.json) zur Laufzeit.
// Der Vertrag wird einmal geladen und nie verändert. Die Reihenfolge der Werte und Absichten
// MUSS der von protokoll.h entsprechen (rp_werte, rp_absichten): n_vertrag_laden prüft das,
// damit der Code Werte über RP_W_* und Absichten über RP_A_* ansprechen kann.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "protokoll.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NV_MAX_STUFEN 8
#define NV_MAX_WEG 8
#define NV_MAX_SEITENWECHSEL 16
#define NV_MAX_REGELN 96   // Was darüber liegt, fiele beim Laden still weg. 55 mit den Geräte-Regeln (licht., summer., mini.), Platz für weitere
#define NV_MAX_FEHLER 32
#define NV_MAX_VPS 64
#define NV_MAX_ENDPUNKTE 10
#define NV_MAX_MTYPEN 8     // Matter-Endpunkt-Typen (temperatursensor, ein_aus, kontaktsensor, wassermelder, energiesensor)
#define NV_MAX_QUELLEN 8
#define NV_MAX_LISTE 8
#define NV_MAX_ZIEL 2
#define NV_MAX_ABBILDUNG 8
#define NV_MAX_KANDIDATEN 8
#define NV_MAX_STATUS 8

// Ein Wert, wie er im Zustand steht: null, bool, Zahl, Text. NW_OBJEKT nur für bezug.letzter.
typedef enum { NW_NULL = 0, NW_BOOL, NW_ZAHL, NW_TEXT, NW_OBJEKT } n_wart_t;
#ifndef N_TEXT_MAX   // Der kleine Bau (ESP32-C3) setzt einen kleineren Wert für alle Komponenten
#define N_TEXT_MAX 112
#endif
typedef struct {
    uint8_t art;
    bool b;
    double z;
    char t[N_TEXT_MAX];
} n_wert_t;

static inline n_wert_t nw_null(void) { n_wert_t w = {0}; return w; }
n_wert_t nw_bool(bool b);
n_wert_t nw_zahl(double z);
n_wert_t nw_text(const char *t);
bool nw_gleich(const n_wert_t *a, const n_wert_t *b);   // Python ==
bool nw_ist_null(const n_wert_t *w);

// Fester Wert aus dem Vertrag (Text zeigt in den Vertragsspeicher)
typedef struct {
    uint8_t art;
    bool b;
    double z;
    const char *t;
} n_lit_t;
n_wert_t nl_wert(const n_lit_t *l);

typedef enum { NQ_KEINE, NQ_VP, NQ_ABGELEITET, NQ_SHELLY, NQ_BOX } nv_quellart_t;
typedef enum { NVP_WERT, NVP_BIT, NVP_GLEICH, NVP_UNGLEICH, NVP_ABBILDUNG } nv_vpart_t;
typedef enum { NU_DIREKT, NU_MINUS1000, NU_MINUS100, NU_JAHR2000, NU_IGNORIEREN, NU_UNBEKANNT } nv_umrechnung_t;

typedef struct {
    uint16_t roh;
    n_lit_t wert;
} nv_abbildung_t;

typedef struct {
    const char *id;
    const char *label;
    const char *einheit;
    const char *hinweis;
    rp_typ_t typ;
    rp_status_t status;
    const char *herkunft;           // NULL = keine
    nv_quellart_t quellart;
    uint16_t vp;
    nv_vpart_t vpart;
    int32_t param;                  // Bit, gleich, ungleich
    nv_abbildung_t abbildung[NV_MAX_ABBILDUNG];
    uint8_t n_abbildung;
    nv_umrechnung_t um;             // Umrechnung an der VP-Adresse
    const char *extern_feld;        // shelly/box: Feldname
    uint16_t kandidaten[NV_MAX_KANDIDATEN];
    uint8_t n_kandidaten;
} nv_wert_t;

typedef struct {
    const char *art;
    const char *label;
    const char *wert_typ;           // NULL, "bool", "int", "enum", "datetime"
    const char *einheit;
    bool hat_bereich;
    double lo, hi;
    double tasten_lo, tasten_hi;    // engere Grenzen über Rockets Tasten (tasten_bereich), sonst wie lo/hi
    const char *werte[NV_MAX_LISTE];
    uint8_t n_werte;
    const char *stufe;
    const char *quellen[NV_MAX_QUELLEN];
    uint8_t n_quellen;
    const char *status;
    const char *luecke;
    bool intern;
    bool weg_vollstaendig;
    int ziel_wert[NV_MAX_ZIEL];     // RP_W_*
    bool ziel_ist_wert[NV_MAX_ZIEL];// soll == "wert" (der mitgeschickte Wert)
    n_lit_t ziel_soll[NV_MAX_ZIEL];
    uint8_t n_ziel;
    int weg_letzte_taste;           // -1 = keiner
    int weg_letzte_seite;
    uint8_t weg_schritte;
    int16_t weg_taste[NV_MAX_WEG];  // Schritte der Tastenfolge (-1 = Taste unbekannt)
    int16_t weg_seite[NV_MAX_WEG];  // Seite, auf der die Taste gedrückt wird (-1 = unbekannt)
    int16_t weg_minus[NV_MAX_WEG];  // Gegentaste bei „wiederholen: differenz“ (-1 = keine)
    bool weg_wdh[NV_MAX_WEG];       // Schritt wiederholt sich |Soll − Ist| / schritt mal (+ taste, − minus_taste)
    bool wiederholt;                // irgendein Schritt wiederholt sich (längere Frist)
    bool kippen;                    // Weg kippt nur: gilt nur, wenn Ist ≠ Soll (Ziel muss bool sein)
    double schritt;                 // Schrittweite bei int-Absichten (Standard 1)
} nv_absicht_t;

typedef enum { NR_ZAHL, NR_TEXT } nv_regelart_t;
typedef struct {
    const char *id;
    const char *label;
    const char *einheit;
    nv_regelart_t art;
    bool ganzzahl;                  // Standard ist int (Standard null: Bereich ganzzahlig) und ohne „nachkomma“
    uint8_t nachkomma;              // erlaubte Nachkommastellen (Vertrag), 0 = nicht festgelegt
    bool ohne_standard;             // Standard null = nicht gesetzt (NAN); null ist dann auch als Wert erlaubt
    double standard_z;
    const char *standard_t;
    bool hat_bereich;
    double lo, hi;
    const char *werte[NV_MAX_LISTE];
    uint8_t n_werte;
    bool nur_lesen;
    bool zeitformat;                // Standard ist HH:MM
} nv_regel_t;

typedef struct {
    int nummer;
    const char *titel;              // kurz („Kessel füllt nicht“)
    const char *text;               // was passiert ist
    const char *tun;                // was zu tun ist (NULL = ohne)
} nv_fehler_t;

typedef struct {
    uint16_t adr;
    uint8_t wort;
    const char *name;
    nv_umrechnung_t um;
    const char *um_text;
    const char *status;
    const char *text;
    const char *richtung;
    const char *adr_hex;
} nv_vp_t;

typedef enum { NME_TEMPERATUR, NME_KONTAKT, NME_EIN_AUS, NME_WASSERMELDER, NME_ENERGIESENSOR, NME_ANDERS } nv_mtyp_t;
typedef struct {
    int id;
    const char *name;
    const char *typ;                // Typname aus dem Vertrag
    nv_mtyp_t mtyp;
    int wert;                       // RP_W_*
    const char *stufe;
    bool geplant;
    const char *text;
    bool hat_gleich;
    n_lit_t gleich;
    int ein_absicht, aus_absicht;   // RP_A_* (ein_aus), sonst -1
    bool ein_hat_wert, aus_hat_wert;
    n_lit_t ein_wert, aus_wert;
} nv_endpunkt_t;

typedef struct {
    const char *name;
    const char *geraetetyp_hex, *geraetetyp_name, *cluster_hex, *cluster_name, *attribut;
    uint32_t geraetetyp, cluster;
} nv_mtypinfo_t;

#define NV_MAX_WARTUNG 6
typedef struct {
    const char *art, *label, *regel, *text;
    bool bezuege;                   // grundlage "bezuege", sonst "monate"
    int seit, faellig;              // RP_W_*
} nv_wartung_t;

typedef struct {
    // Kopf
    int version;
    const char *stand;
    const char *art;                // "echt" | "demo"
    int link_version;
    const char *status_stufen[NV_MAX_STATUS];
    uint8_t n_status_stufen;
    // Seitenwechsel, die das Original-Display selbst macht (Meldung statt Taste)
    struct {
        int16_t von, nach;
    } seitenwechsel[NV_MAX_SEITENWECHSEL];
    uint8_t n_seitenwechsel;
    // Inhalt
    nv_wert_t werte[RP_W_ANZAHL];
    nv_absicht_t absichten[RP_A_ANZAHL];
    const char *stufen[NV_MAX_STUFEN];
    const char *stufe_label[NV_MAX_STUFEN];
    uint8_t n_stufen;
    nv_regel_t regeln[NV_MAX_REGELN];
    uint8_t n_regeln;
    nv_fehler_t fehler[NV_MAX_FEHLER];
    uint8_t n_fehler;
    nv_vp_t vps[NV_MAX_VPS];
    uint8_t n_vps;
    // Matter
    bool matter;
    const char *matter_stand;
    const char *matter_geraet_json; // Objekt matter.geraet als JSON-Text
    const char *matter_name, *matter_hersteller;
    uint16_t vendor_id, product_id;
    uint8_t entdeckung_bits;
    const char *entdeckung[4];
    uint8_t n_entdeckung;
    nv_mtypinfo_t mtypen[NV_MAX_MTYPEN];
    uint8_t n_mtypen;
    nv_endpunkt_t endpunkte[NV_MAX_ENDPUNKTE];
    uint8_t n_endpunkte;
    // Wartungs-Erinnerungen (§11)
    nv_wartung_t wartung[NV_MAX_WARTUNG];
    uint8_t n_wartung;
    // Rohtext (für GET /api/v1/vertrag) und Speicher der Texte
    const char *json;
    size_t json_len;
    void *arena;
} n_vertrag_t;

// Lädt den Vertrag aus JSON-Text (der Text muss so lange gültig bleiben wie der Vertrag).
// fehler: Grund, wenn das Ergebnis false ist.
bool n_vertrag_laden(n_vertrag_t *v, const char *json, size_t len, char *fehler, size_t fehler_max);
void n_vertrag_frei(n_vertrag_t *v);

int nv_stufe_index(const n_vertrag_t *v, const char *stufe);  // unbekannt → -1
const char *nv_stufe_label(const n_vertrag_t *v, const char *stufe);
const nv_regel_t *nv_regel(const n_vertrag_t *v, const char *id, int *index);
const nv_fehler_t *nv_fehler(const n_vertrag_t *v, int nummer);
const nv_vp_t *nv_vp_an(const n_vertrag_t *v, uint16_t adr, int *wortindex);
bool nv_verwertbar_status(rp_status_t s);
bool nv_verwertbar(const n_vertrag_t *v, int wert);
const char *nv_status_text(rp_status_t s);
int nv_absicht_index(const n_vertrag_t *v, const char *art);   // -1 = unbekannt
bool nv_quelle_erlaubt(const nv_absicht_t *a, const char *quelle);
const nv_mtypinfo_t *nv_mtyp(const n_vertrag_t *v, const char *name);

#ifdef __cplusplus
}
#endif
