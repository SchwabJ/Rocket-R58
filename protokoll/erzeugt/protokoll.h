/* ERZEUGT von werkzeuge/protokoll_gen.py aus protokoll/protokoll.yaml – nicht von Hand ändern. */

#pragma once
#include <stdint.h>
#include <stdbool.h>

#define RP_VERTRAG_VERSION 1
#define RP_VERTRAG_STAND "2026-12-10"
#define RP_LINK_VERSION 1

typedef enum { RP_ST_OFFEN, RP_ST_HYPOTHESE, RP_ST_WAHRSCHEINLICH, RP_ST_BELEGT, RP_ST_GEPLANT, RP_ST_ANZAHL } rp_status_t;
typedef enum { RP_HK_GEMESSEN, RP_HK_ABGELEITET, RP_HK_GESCHAETZT, RP_HK_KEINE } rp_herkunft_t;
typedef enum { RP_T_FLOAT, RP_T_INT, RP_T_BOOL, RP_T_ENUM, RP_T_TEXT, RP_T_DATETIME, RP_T_OBJEKT } rp_typ_t;

typedef struct {
    const char *id;          /* Schlüssel in zustand.werte */
    const char *label;
    const char *einheit;     /* NULL = ohne */
    rp_typ_t typ;
    rp_status_t status;      /* Stand beim Übersetzen; zur Laufzeit gilt der Status aus dem Zustand */
    const char *const *enum_werte;
    uint8_t enum_n;
    int16_t min, max;        /* bereich, sonst 0/0 */
} rp_wert_def_t;

typedef enum {
    RP_W_MASCHINE_ZUSTAND,
    RP_W_MASCHINE_STANDBY,
    RP_W_MASCHINE_SEITE,
    RP_W_MASCHINE_LAUFZEIT_S,
    RP_W_MASCHINE_UHR,
    RP_W_MASCHINE_UHR_ABWEICHUNG_S,
    RP_W_MASCHINE_WOCHENTAG,
    RP_W_MASCHINE_EINHEIT,
    RP_W_MASCHINE_WASSER_NIEDRIG,
    RP_W_MASCHINE_LECK,
    RP_W_MASCHINE_GEFAHR,
    RP_W_KESSEL_KAFFEE_IST,
    RP_W_KESSEL_KAFFEE_SOLL,
    RP_W_KESSEL_KAFFEE_HEIZT,
    RP_W_KESSEL_DAMPF_IST,
    RP_W_KESSEL_DAMPF_SOLL,
    RP_W_KESSEL_DAMPF_HEIZT,
    RP_W_KESSEL_DAMPF_AN,
    RP_W_KESSEL_KAFFEE_AM_SOLL,
    RP_W_KESSEL_KAFFEE_AM_SOLL_SEIT,
    RP_W_KESSEL_DAMPF_AM_SOLL,
    RP_W_KESSEL_DAMPF_AM_SOLL_SEIT,
    RP_W_ECO_EINSTELLUNG,
    RP_W_ECO_AN,
    RP_W_KALENDER_ROCKET_AN,
    RP_W_BEZUG_LAEUFT,
    RP_W_BEZUG_DAUER_S,
    RP_W_BEZUG_HEUTE,
    RP_W_BEZUG_WOCHE,
    RP_W_BEZUG_GESAMT,
    RP_W_BEZUG_KAFFEE_G_HEUTE,
    RP_W_BEZUG_LETZTER,
    RP_W_BEZUG_LETZTER_URTEIL,
    RP_W_BEZUG_LETZTER_ERHOLUNG_S,
    RP_W_BEZUG_SCHNITT_S,
    RP_W_BEZUG_LETZTE,
    RP_W_BEREITSCHAFT_PHASE,
    RP_W_BEREITSCHAFT_REST_S,
    RP_W_BEREITSCHAFT_NOCH_MIN,
    RP_W_BEREITSCHAFT_FORTSCHRITT,
    RP_W_BEREITSCHAFT_BEREIT_UM,
    RP_W_BEREITSCHAFT_TEILUNG,
    RP_W_BEREITSCHAFT_BEREIT_SEIT,
    RP_W_AUFHEIZEN_LETZTE_S,
    RP_W_AUFHEIZEN_ERWARTET_S,
    RP_W_PLAN_NAECHSTER,
    RP_W_FEHLER_NUMMER,
    RP_W_FEHLER_TEXT,
    RP_W_FEHLER_SEIT,
    RP_W_NETZ_LEISTUNG_W,
    RP_W_NETZ_ENERGIE_HEUTE_KWH,
    RP_W_NETZ_WARMHALTEN_W,
    RP_W_NETZ_STECKDOSE_AN,
    RP_W_BOX_MODUS,
    RP_W_BOX_FREIGABE,
    RP_W_BOX_LATCH,
    RP_W_BOX_GESPERRT,
    RP_W_BOX_ORIGINAL_SCHALTER,
    RP_W_WARTUNG_RUECKSPUELEN_SEIT,
    RP_W_WARTUNG_RUECKSPUELEN_FAELLIG,
    RP_W_WARTUNG_FILTER_SEIT_TAGE,
    RP_W_WARTUNG_FILTER_FAELLIG,
    RP_W_WARTUNG_ENTKALKEN_SEIT_TAGE,
    RP_W_WARTUNG_ENTKALKEN_FAELLIG,
    RP_W_WARTUNG_FAELLIG,
    RP_W_LEERLAUF_PHASE,
    RP_W_LEERLAUF_REST_S,
    RP_W_BOOTSCHUTZ_AKTIV,
    RP_W_BOOTSCHUTZ_NEUSTARTS,
    RP_W_ANZAHL
} rp_wert_t;

typedef struct {
    const char *art;
    const char *label;
    const char *stufe;
    const char *einheit;
    const char *wert_typ;    /* NULL, "bool", "int", "enum", "datetime" */
    int16_t min, max, schritt;
    bool nur_lokal;
    bool intern;
} rp_absicht_def_t;

typedef enum {
    RP_A_EIN,
    RP_A_STANDBY,
    RP_A_ECO,
    RP_A_DAMPFKESSEL,
    RP_A_SOLL_KAFFEE,
    RP_A_SOLL_DAMPF,
    RP_A_UHR_STELLEN,
    RP_A_FREIGABE,
    RP_A_SPERRE,
    RP_A_ABWESEND_BIS,
    RP_A_ZEITPLAN_AKTIV,
    RP_A_WARTUNG_ERLEDIGT,
    RP_A_BOOTSCHUTZ_ZURUECKSETZEN,
    RP_A_ANZAHL
} rp_absicht_t;

extern const char *const rp_status_namen[RP_ST_ANZAHL];
extern const rp_wert_def_t rp_werte[RP_W_ANZAHL];
extern const rp_absicht_def_t rp_absichten[RP_A_ANZAHL];
rp_status_t rp_status_aus_text(const char *s);  /* unbekannt → RP_ST_OFFEN */
rp_herkunft_t rp_herkunft_aus_text(const char *s);
rp_wert_t rp_wert_suchen(const char *id);       /* unbekannt → RP_W_ANZAHL */
rp_absicht_t rp_absicht_suchen(const char *art); /* unbekannt → RP_A_ANZAHL */

/* Regeln: Standardwerte (zur Laufzeit gelten die Werte von N) */
#define RP_REGEL_HEIZUNG_KAFFEE_W 1400
#define RP_REGEL_HEIZUNG_DAMPF_W 1400
#define RP_REGEL_BEREITSCHAFT_Z_OFFSET_K -1
#define RP_REGEL_BEREITSCHAFT_WARM_AB_C 50
#define RP_REGEL_BEREITSCHAFT_N_MIN 10
#define RP_REGEL_BEREITSCHAFT_RUECKFALL_K 3
#define RP_REGEL_SHOT_ZIEL_VON_S NAN  /* nicht gesetzt */
#define RP_REGEL_SHOT_ZIEL_BIS_S NAN  /* nicht gesetzt */
#define RP_REGEL_SHOT_WARN_AB_S NAN  /* nicht gesetzt */
#define RP_REGEL_SHOT_DOSIS_DOPPELT_G NAN  /* nicht gesetzt */
#define RP_REGEL_BEZUGSKLASSEN_GESTE_BIS_S 1
#define RP_REGEL_BEZUGSKLASSEN_SPUELEN_BIS_S 8
#define RP_REGEL_BEZUGSKLASSEN_BEZUG_BIS_S 60
#define RP_REGEL_LEERLAUF_ABSENKEN_NACH_MIN 0
#define RP_REGEL_LEERLAUF_STANDBY_NACH_MIN 0
#define RP_REGEL_LEERLAUF_ABGESENKT_KAFFEE_C 90
#define RP_REGEL_LEERLAUF_ABGESENKT_DAMPF_C 117
#define RP_REGEL_SICHERHEIT_BOOTSCHUTZ_NEUSTARTS 3
#define RP_REGEL_SICHERHEIT_BOOTSCHUTZ_FENSTER_MIN 10
#define RP_REGEL_SICHERHEIT_UNBEAUFSICHTIGT_MAX_MIN 60
#define RP_REGEL_FERN_EIN_MODUS "frei"
#define RP_REGEL_WARTUNG_RUECKSPUELEN_BEZUEGE NAN  /* nicht gesetzt */
#define RP_REGEL_WARTUNG_FILTER_MONATE NAN  /* nicht gesetzt */
#define RP_REGEL_WARTUNG_ENTKALKEN_MONATE NAN  /* nicht gesetzt */
#define RP_REGEL_WARTUNG_HAERTE_DH 0
#define RP_REGEL_ENERGIE_PREIS_CT_KWH NAN  /* nicht gesetzt */
#define RP_REGEL_ENERGIE_PUMPE_W 150
#define RP_REGEL_ENERGIE_GRUNDLAST_W 3
#define RP_REGEL_ANZEIGE_TEMPERATUR "C"
#define RP_REGEL_ANZEIGE_DRUCK "bar"
#define RP_REGEL_UHR_QUELLE "internet"
#define RP_REGEL_UHR_ZONE "Europe/Berlin"
#define RP_REGEL_ANZEIGE_HELLIGKEIT_TAG 100
#define RP_REGEL_ANZEIGE_HELLIGKEIT_NACHT 40
#define RP_REGEL_ANZEIGE_HELLIGKEIT_STANDBY 15
#define RP_REGEL_ANZEIGE_NACHT_VON "22:00"
#define RP_REGEL_ANZEIGE_NACHT_BIS "06:00"
#define RP_REGEL_ANZEIGE_SHOTS_TASTE "an"
#define RP_REGEL_ANZEIGE_SCHONER_MIN 10
#define RP_REGEL_ANZEIGE_BEZUG_RUECKKEHR_S 30
#define RP_REGEL_LED_AN "aus"
#define RP_REGEL_LED_STANDBY "aus"
#define RP_REGEL_LED_AUFHEIZEN "an"
#define RP_REGEL_LED_FEHLER "an"
#define RP_REGEL_ANZEIGE_AUSSEHEN "A"
#define RP_REGEL_WEB_AUSSEHEN "B"
#define RP_REGEL_PLATINE_SOFTWARE "auto"
#define RP_REGEL_MUEHLE_EINSCHALTEN "aufgeheizt"
#define RP_REGEL_MUEHLE_AUS_MIT_STANDBY "an"
#define RP_REGEL_MUEHLE_NACHLAUF_S 60
#define RP_REGEL_SHOT_AUSBEUTE_G NAN  /* nicht gesetzt */
#define RP_REGEL_SHOT_ENDE_ART "aus"
#define RP_REGEL_SHOT_ENDE_S 35
#define RP_REGEL_SHOT_ENDE_AB "hebel"
#define RP_REGEL_SHOT_ENDE_NOTGRENZE_S 0
#define RP_REGEL_SHOT_EMPFEHLUNG "an"
#define RP_REGEL_SHOT_EMPFEHLUNG_DOSIS_PROZENT 3
#define RP_REGEL_SHOT_EMPFEHLUNG_ZEIT_PROZENT 15
#define RP_REGEL_SHOT_ENDE_LERNEN "an"
#define RP_REGEL_WAAGE_AUS_NACH_MIN 2
#define RP_REGEL_WAAGE_AKKU_WARNUNG "an"
#define RP_REGEL_FUNK_BLUETOOTH "bedarf"
#define RP_REGEL_WARTUNG_ENTKALKEN_LITER NAN  /* nicht gesetzt */
#define RP_REGEL_WARTUNG_FILTER_LITER NAN  /* nicht gesetzt */
#define RP_REGEL_DIAGNOSE_WARN_HEIZSTROM "an"
#define RP_REGEL_DIAGNOSE_WARN_HEIZSTROM_PROZENT 25
#define RP_REGEL_DIAGNOSE_WARN_HEIZSTROM_MESSUNGEN 3
#define RP_REGEL_DIAGNOSE_WARN_NULLPUNKT "an"
#define RP_REGEL_DIAGNOSE_WARN_NULLPUNKT_MV 100
#define RP_REGEL_DIAGNOSE_WARN_NEUSTARTS "an"
#define RP_REGEL_DIAGNOSE_WARN_NEUSTARTS_ANZAHL 3
#define RP_REGEL_DIAGNOSE_WARN_NEUSTARTS_STUNDEN 24
#define RP_REGEL_DIAGNOSE_WARN_FEHLER "an"
#define RP_REGEL_DIAGNOSE_WARN_FEHLER_ANZAHL 3
#define RP_REGEL_DIAGNOSE_WARN_FEHLER_STUNDEN 24
#define RP_REGEL_DIAGNOSE_WARN_FUELLVENTIL "an"
#define RP_REGEL_DIAGNOSE_WARN_FUELLVENTIL_BEZUEGE 3
#define RP_REGEL_DIAGNOSE_WARN_FUELLVENTIL_K_MIN 9
#define RP_REGEL_DIAGNOSE_WARN_NACHFUELLEN "an"
#define RP_REGEL_DIAGNOSE_WARN_NACHFUELLEN_ML 400
#define RP_REGEL_DIAGNOSE_WARN_ZULAUF "an"
#define RP_REGEL_LICHT_MODUS "zustand"
#define RP_REGEL_LICHT_ROT 255
#define RP_REGEL_LICHT_GRUEN 170
#define RP_REGEL_LICHT_BLAU 80
#define RP_REGEL_LICHT_HELLIGKEIT_TAG 60
#define RP_REGEL_LICHT_HELLIGKEIT_NACHT 10
#define RP_REGEL_LICHT_BEZUG_PLUS 30
#define RP_REGEL_LICHT_ANZAHL 25
#define RP_REGEL_SUMMER_MODUS "an"
#define RP_REGEL_SUMMER_LAUTSTAERKE 30
#define RP_REGEL_SUMMER_LAUTSTAERKE_NACHT 0
#define RP_REGEL_SUMMER_BEREIT "an"
#define RP_REGEL_SUMMER_ZIEL_ERREICHT "an"
#define RP_REGEL_SUMMER_BEZUG_ENDE "an"
#define RP_REGEL_SUMMER_FEHLER "an"
#define RP_REGEL_SUMMER_ERINNERUNG "an"
#define RP_REGEL_SUMMER_TASTE "aus"
#define RP_REGEL_MINI_PROTOKOLL "keins"
#define RP_REGEL_MINI_BAUD 115200
#define RP_REGEL_MINI_MITSCHNITT "an"
#define RP_REGEL_MINI_HELLIGKEIT_TAG 100
#define RP_REGEL_MINI_AN "an"
#define RP_REGEL_MINI_TIMER "an"
#define RP_REGEL_MINI_HEIZEN "an"
#define RP_REGEL_MINI_PUMPE "an"
#define RP_REGEL_MINI_BEREIT "an"
#define RP_REGEL_MINI_HALTEN_S 20
#define RP_REGEL_MINI_HELLIGKEIT_NACHT 30

/* Fehler der Maschine (Fehlerseiten der Original-Oberfläche) */
typedef struct {
    uint16_t nummer;
    const char *titel;       /* kurz, Endbenutzer-Sprache */
    const char *text;        /* was passiert ist */
    const char *tun;         /* was zu tun ist; NULL = ohne */
    uint8_t seite;           /* DGUS-Seite der Fehlermeldung */
    rp_status_t status;
} rp_fehler_def_t;
#define RP_FEHLER_ANZAHL 1
extern const rp_fehler_def_t rp_fehler[];
const rp_fehler_def_t *rp_fehler_suchen(int nummer); /* unbekannt → NULL */

/* Rohvariablen (DGUS-VP-Adressen) */
#define RP_VP_DWIN_HELLIGKEIT 0x0082  /* belegt */
#define RP_VP_DWIN_SEITENWECHSEL 0x0084  /* belegt */
#define RP_VP_TASTENCODE 0x1000  /* belegt */
#define RP_VP_SEITE 0x1001  /* belegt */
#define RP_VP_VP1002 0x1002  /* offen */
#define RP_VP_VP1010 0x1010  /* belegt */
#define RP_VP_TEMP_A 0x1011  /* wahrscheinlich */
#define RP_VP_TEMP_B 0x1012  /* wahrscheinlich */
#define RP_VP_PUFFER_WORT4 0x1013  /* belegt */
#define RP_VP_PUFFER_WORT5 0x1014  /* belegt */
#define RP_VP_FEHLERNUMMER 0x1015  /* wahrscheinlich */
#define RP_VP_VP1016 0x1016  /* wahrscheinlich */
#define RP_VP_VP1017 0x1017  /* offen */
#define RP_VP_WOCHENTAG 0x1018  /* wahrscheinlich */
#define RP_VP_UHR_MINUTE 0x1019  /* belegt */
#define RP_VP_UHR_STUNDE 0x101A  /* belegt */
#define RP_VP_UHR_TAG 0x101B  /* belegt */
#define RP_VP_UHR_MONAT 0x101C  /* belegt */
#define RP_VP_UHR_JAHR 0x101D  /* wahrscheinlich */
#define RP_VP_VP101E 0x101E  /* belegt */
#define RP_VP_STARTKENNUNG 0x1041  /* hypothese */
#define RP_VP_EINST_1100 0x1100  /* wahrscheinlich */
#define RP_VP_EINST_1101 0x1101  /* belegt */
#define RP_VP_EINST_1102 0x1102  /* belegt */
#define RP_VP_SOLL_KAFFEE 0x1103  /* wahrscheinlich */
#define RP_VP_SOLL_DAMPF 0x1104  /* wahrscheinlich */
#define RP_VP_EINST_1105 0x1105  /* belegt */
#define RP_VP_EINST_1106 0x1106  /* offen */
#define RP_VP_EINST_1107 0x1107  /* offen */
#define RP_VP_EINST_1108 0x1108  /* offen */
#define RP_VP_EINST_1109 0x1109  /* offen */
#define RP_VP_KAL_WOCHENTAG 0x1110  /* belegt */
#define RP_VP_KAL_1111 0x1111  /* offen */
#define RP_VP_KAL_ZEITEN 0x1113  /* belegt */
#define RP_VP_KAL_UHRZEIT1_AN 0x111B  /* belegt */
#define RP_VP_UHR_PUFFER 0x1200  /* belegt */
#define RP_VP_INIT_TABELLE 0x2000  /* offen */

/* Tastencodes der Original-Oberfläche */
#define RP_TASTE_1 1  /* Menü → Heizkessel (Seite 5) (wahrscheinlich) */
#define RP_TASTE_2 2  /* Hauptseite „•••“ → Seite 7 (wahrscheinlich) */
#define RP_TASTE_9 9  /* Schalter im Menü, VP 1101 kippt (belegt) */
#define RP_TASTE_12 12  /* Übernehmen: Maschine liest VP 1100 ×10 (belegt) */
#define RP_TASTE_13 13  /* Menü → Datum / Uhrzeit, füllt VP 1200–1204 (belegt) */
#define RP_TASTE_21 21  /* Minus (belegt) */
#define RP_TASTE_22 22  /* Plus (belegt) */
#define RP_TASTE_25 25  /* Zurück, übernimmt die Uhr (belegt) */
#define RP_TASTE_26 26  /* unbekannt (offen) */
#define RP_TASTE_43 43  /* unbekannt (offen) */
#define RP_TASTE_47 47  /* zurück zur Hauptseite / zum Menü (wahrscheinlich) */
