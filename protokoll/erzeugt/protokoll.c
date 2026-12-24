/* ERZEUGT von werkzeuge/protokoll_gen.py aus protokoll/protokoll.yaml – nicht von Hand ändern. */

#include "protokoll.h"
#include <string.h>

const char *const rp_status_namen[RP_ST_ANZAHL] = {"offen", "hypothese", "wahrscheinlich", "belegt", "geplant"};
static const char *const ew_maschine_zustand[] = {"aus", "start", "standby", "eco", "aufheizen", "bereit", "bezug", "fehler", "unbekannt"};
static const char *const ew_maschine_einheit[] = {"C", "F"};
static const char *const ew_bezug_letzter_urteil[] = {"kurz", "ziel", "lang", "warnung"};
static const char *const ew_bereitschaft_phase[] = {"aus", "aufheizen", "gruppe", "bereit", "kuehlt"};
static const char *const ew_box_modus[] = {"PASSIV", "INLINE_W", "SCHREIB_G", "PROXY", "LESEN_OHNE_BOX"};
static const char *const ew_box_freigabe[] = {"unscharf", "scharf", "unbeaufsichtigt"};
static const char *const ew_leerlauf_phase[] = {"inaktiv", "bereit", "abgesenkt"};

const rp_wert_def_t rp_werte[RP_W_ANZAHL] = {
    [RP_W_MASCHINE_ZUSTAND] = {"maschine.zustand", "Zustand", NULL, RP_T_ENUM, RP_ST_WAHRSCHEINLICH, ew_maschine_zustand, 9, 0, 0},
    [RP_W_MASCHINE_STANDBY] = {"maschine.standby", "Standby", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_MASCHINE_SEITE] = {"maschine.seite", "Seite am Original", NULL, RP_T_INT, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_MASCHINE_LAUFZEIT_S] = {"maschine.laufzeit_s", "Läuft seit", "s", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_MASCHINE_UHR] = {"maschine.uhr", "Uhr der Maschine", NULL, RP_T_DATETIME, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_MASCHINE_UHR_ABWEICHUNG_S] = {"maschine.uhr_abweichung_s", "Uhrabweichung", "s", RP_T_INT, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_MASCHINE_WOCHENTAG] = {"maschine.wochentag", "Wochentag (Maschine)", NULL, RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_MASCHINE_EINHEIT] = {"maschine.einheit", "Temperatureinheit", NULL, RP_T_ENUM, RP_ST_BELEGT, ew_maschine_einheit, 2, 0, 0},
    [RP_W_MASCHINE_WASSER_NIEDRIG] = {"maschine.wasser_niedrig", "Wasser niedrig", NULL, RP_T_BOOL, RP_ST_OFFEN, NULL, 0, 0, 0},
    [RP_W_MASCHINE_LECK] = {"maschine.leck", "Wasser im Gerät", NULL, RP_T_BOOL, RP_ST_OFFEN, NULL, 0, 0, 0},
    [RP_W_MASCHINE_GEFAHR] = {"maschine.gefahr", "Gefahr: Netzstecker ziehen", NULL, RP_T_BOOL, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_KESSEL_KAFFEE_IST] = {"kessel.kaffee.ist", "Kaffee", "°C", RP_T_FLOAT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_KESSEL_KAFFEE_SOLL] = {"kessel.kaffee.soll", "Kaffee-Soll", "°C", RP_T_INT, RP_ST_BELEGT, NULL, 0, 40, 100},
    [RP_W_KESSEL_KAFFEE_HEIZT] = {"kessel.kaffee.heizt", "Kaffeekessel heizt", NULL, RP_T_BOOL, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_KESSEL_DAMPF_IST] = {"kessel.dampf.ist", "Dampf", "°C", RP_T_FLOAT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_KESSEL_DAMPF_SOLL] = {"kessel.dampf.soll", "Dampf-Soll", "°C", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 40, 126},
    [RP_W_KESSEL_DAMPF_HEIZT] = {"kessel.dampf.heizt", "Dampfkessel heizt", NULL, RP_T_BOOL, RP_ST_OFFEN, NULL, 0, 0, 0},
    [RP_W_KESSEL_DAMPF_AN] = {"kessel.dampf.an", "Dampfkessel an", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_KESSEL_KAFFEE_AM_SOLL] = {"kessel.kaffee.am_soll", "Kaffee am Soll", NULL, RP_T_BOOL, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_KESSEL_KAFFEE_AM_SOLL_SEIT] = {"kessel.kaffee.am_soll_seit", "Kaffee am Soll seit", NULL, RP_T_DATETIME, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_KESSEL_DAMPF_AM_SOLL] = {"kessel.dampf.am_soll", "Dampf am Soll", NULL, RP_T_BOOL, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_KESSEL_DAMPF_AM_SOLL_SEIT] = {"kessel.dampf.am_soll_seit", "Dampf am Soll seit", NULL, RP_T_DATETIME, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_ECO_EINSTELLUNG] = {"eco.einstellung", "ECO-Einstellung", NULL, RP_T_BOOL, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_ECO_AN] = {"eco.an", "ECO-Modus", NULL, RP_T_BOOL, RP_ST_OFFEN, NULL, 0, 0, 0},
    [RP_W_KALENDER_ROCKET_AN] = {"kalender_rocket.an", "Rocket-Kalender", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_BEZUG_LAEUFT] = {"bezug.laeuft", "Bezug läuft", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_BEZUG_DAUER_S] = {"bezug.dauer_s", "Shot-Timer", "s", RP_T_FLOAT, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_BEZUG_HEUTE] = {"bezug.heute", "Bezüge heute", NULL, RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEZUG_WOCHE] = {"bezug.woche", "Bezüge 7 Tage", NULL, RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEZUG_GESAMT] = {"bezug.gesamt", "Bezüge gesamt", NULL, RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEZUG_KAFFEE_G_HEUTE] = {"bezug.kaffee_g_heute", "Kaffee heute", "g", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEZUG_LETZTER] = {"bezug.letzter", "Letzter Bezug", NULL, RP_T_OBJEKT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEZUG_LETZTER_URTEIL] = {"bezug.letzter.urteil", "Urteil", NULL, RP_T_ENUM, RP_ST_WAHRSCHEINLICH, ew_bezug_letzter_urteil, 4, 0, 0},
    [RP_W_BEZUG_LETZTER_ERHOLUNG_S] = {"bezug.letzter.erholung_s", "Erholung", "s", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEZUG_SCHNITT_S] = {"bezug.schnitt_s", "Schnitt", "s", RP_T_FLOAT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEZUG_LETZTE] = {"bezug.letzte", "Letzte Bezüge", NULL, RP_T_OBJEKT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEREITSCHAFT_PHASE] = {"bereitschaft.phase", "Bereitschaft", NULL, RP_T_ENUM, RP_ST_WAHRSCHEINLICH, ew_bereitschaft_phase, 5, 0, 0},
    [RP_W_BEREITSCHAFT_REST_S] = {"bereitschaft.rest_s", "Bereit in", "s", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEREITSCHAFT_NOCH_MIN] = {"bereitschaft.noch_min", "Noch etwa", "min", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEREITSCHAFT_FORTSCHRITT] = {"bereitschaft.fortschritt", "Fortschritt", NULL, RP_T_FLOAT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEREITSCHAFT_BEREIT_UM] = {"bereitschaft.bereit_um", "Bereit gegen", NULL, RP_T_DATETIME, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEREITSCHAFT_TEILUNG] = {"bereitschaft.teilung", "Teilung", NULL, RP_T_FLOAT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BEREITSCHAFT_BEREIT_SEIT] = {"bereitschaft.bereit_seit", "Bereit seit", NULL, RP_T_DATETIME, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_AUFHEIZEN_LETZTE_S] = {"aufheizen.letzte_s", "Letzte Aufwärmzeit", "s", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_AUFHEIZEN_ERWARTET_S] = {"aufheizen.erwartet_s", "Erwartete Aufwärmzeit", "s", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_PLAN_NAECHSTER] = {"plan.naechster", "Nächster Plan", NULL, RP_T_OBJEKT, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_FEHLER_NUMMER] = {"fehler.nummer", "Fehlernummer", NULL, RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_FEHLER_TEXT] = {"fehler.text", "Fehler", NULL, RP_T_TEXT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_FEHLER_SEIT] = {"fehler.seit", "Fehler seit", NULL, RP_T_DATETIME, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_NETZ_LEISTUNG_W] = {"netz.leistung_w", "Leistung", "W", RP_T_FLOAT, RP_ST_GEPLANT, NULL, 0, 0, 0},
    [RP_W_NETZ_ENERGIE_HEUTE_KWH] = {"netz.energie_heute_kwh", "Energie heute", "kWh", RP_T_FLOAT, RP_ST_GEPLANT, NULL, 0, 0, 0},
    [RP_W_NETZ_WARMHALTEN_W] = {"netz.warmhalten_w", "Warmhalten", "W", RP_T_FLOAT, RP_ST_GEPLANT, NULL, 0, 0, 0},
    [RP_W_NETZ_STECKDOSE_AN] = {"netz.steckdose_an", "Steckdose", NULL, RP_T_BOOL, RP_ST_GEPLANT, NULL, 0, 0, 0},
    [RP_W_BOX_MODUS] = {"box.modus", "Box-Modus", NULL, RP_T_ENUM, RP_ST_GEPLANT, ew_box_modus, 5, 0, 0},
    [RP_W_BOX_FREIGABE] = {"box.freigabe", "Fern-Ein", NULL, RP_T_ENUM, RP_ST_GEPLANT, ew_box_freigabe, 3, 0, 0},
    [RP_W_BOX_LATCH] = {"box.latch", "Sperre nach Schutzaktion", NULL, RP_T_BOOL, RP_ST_GEPLANT, NULL, 0, 0, 0},
    [RP_W_BOX_GESPERRT] = {"box.gesperrt", "Gesperrt", NULL, RP_T_BOOL, RP_ST_GEPLANT, NULL, 0, 0, 0},
    [RP_W_BOX_ORIGINAL_SCHALTER] = {"box.original_schalter", "Schalter „Original“", NULL, RP_T_BOOL, RP_ST_GEPLANT, NULL, 0, 0, 0},
    [RP_W_WARTUNG_RUECKSPUELEN_SEIT] = {"wartung.rueckspuelen.seit", "Bezüge seit Rückspülen", "Bezüge", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_WARTUNG_RUECKSPUELEN_FAELLIG] = {"wartung.rueckspuelen.faellig", "Rückspülen fällig", NULL, RP_T_BOOL, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_WARTUNG_FILTER_SEIT_TAGE] = {"wartung.filter.seit_tage", "Tage seit Filterwechsel", "Tage", RP_T_INT, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_WARTUNG_FILTER_FAELLIG] = {"wartung.filter.faellig", "Wasserfilter fällig", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_WARTUNG_ENTKALKEN_SEIT_TAGE] = {"wartung.entkalken.seit_tage", "Tage seit Entkalken", "Tage", RP_T_INT, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_WARTUNG_ENTKALKEN_FAELLIG] = {"wartung.entkalken.faellig", "Entkalken fällig", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_WARTUNG_FAELLIG] = {"wartung.faellig", "Wartung fällig", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_LEERLAUF_PHASE] = {"leerlauf.phase", "Leerlauf", NULL, RP_T_ENUM, RP_ST_WAHRSCHEINLICH, ew_leerlauf_phase, 3, 0, 0},
    [RP_W_LEERLAUF_REST_S] = {"leerlauf.rest_s", "Nächste Stufe in", "s", RP_T_INT, RP_ST_WAHRSCHEINLICH, NULL, 0, 0, 0},
    [RP_W_BOOTSCHUTZ_AKTIV] = {"bootschutz.aktiv", "Sicherer Modus", NULL, RP_T_BOOL, RP_ST_BELEGT, NULL, 0, 0, 0},
    [RP_W_BOOTSCHUTZ_NEUSTARTS] = {"bootschutz.neustarts", "Neustarts in Folge", NULL, RP_T_INT, RP_ST_BELEGT, NULL, 0, 0, 0},
};

const rp_absicht_def_t rp_absichten[RP_A_ANZAHL] = {
    [RP_A_EIN] = {"ein", "Einschalten", "1b", NULL, NULL, 0, 0, 0, false, false},
    [RP_A_STANDBY] = {"standby", "Standby", "1b", NULL, NULL, 0, 0, 0, false, false},
    [RP_A_ECO] = {"eco", "ECO-Modus", "2", NULL, "bool", 0, 0, 0, false, false},
    [RP_A_DAMPFKESSEL] = {"dampfkessel", "Dampfkessel", "3", NULL, "bool", 0, 0, 0, false, false},
    [RP_A_SOLL_KAFFEE] = {"soll_kaffee", "Kaffee-Soll", "3", "°C", "int", 40, 100, 1, false, false},
    [RP_A_SOLL_DAMPF] = {"soll_dampf", "Dampf-Soll", "3", "°C", "int", 40, 126, 1, false, false},
    [RP_A_UHR_STELLEN] = {"uhr_stellen", "Uhr stellen (NTP)", "2", NULL, NULL, 0, 0, 0, false, false},
    [RP_A_FREIGABE] = {"freigabe", "Fern-Ein freigeben", "1b", NULL, "enum", 0, 0, 0, true, true},
    [RP_A_SPERRE] = {"sperre", "Sperren", "1a", NULL, "bool", 0, 0, 0, false, true},
    [RP_A_ABWESEND_BIS] = {"abwesend_bis", "Abwesend bis", "1a", NULL, "datetime", 0, 0, 0, false, true},
    [RP_A_ZEITPLAN_AKTIV] = {"zeitplan_aktiv", "Zeitplan aktiv", "1a", NULL, "bool", 0, 0, 0, false, true},
    [RP_A_WARTUNG_ERLEDIGT] = {"wartung_erledigt", "Wartung erledigt", "1a", NULL, "enum", 0, 0, 0, false, true},
    [RP_A_BOOTSCHUTZ_ZURUECKSETZEN] = {"bootschutz_zuruecksetzen", "Sicheren Modus beenden", "1a", NULL, NULL, 0, 0, 0, false, true},
};

const rp_fehler_def_t rp_fehler[] = {
    {1, "Kessel füllt nicht", "Die Maschine hat zu lange Wasser in den Kessel gefüllt und die Heizung abgeschaltet.", "Wasserzulauf und Hahn prüfen, dann die Maschine aus- und wieder einschalten.", 54, RP_ST_BELEGT},
};

const rp_fehler_def_t *rp_fehler_suchen(int nummer) {
    for (int i = 0; i < RP_FEHLER_ANZAHL; i++) if (rp_fehler[i].nummer == nummer) return &rp_fehler[i];
    return NULL;
}

rp_status_t rp_status_aus_text(const char *s) {
    if (!s) return RP_ST_OFFEN;
    for (int i = 0; i < RP_ST_ANZAHL; i++) if (strcmp(s, rp_status_namen[i]) == 0) return (rp_status_t)i;
    return RP_ST_OFFEN;
}

rp_herkunft_t rp_herkunft_aus_text(const char *s) {
    if (!s) return RP_HK_KEINE;
    if (strcmp(s, "gemessen") == 0) return RP_HK_GEMESSEN;
    if (strcmp(s, "abgeleitet") == 0) return RP_HK_ABGELEITET;
    if (strcmp(s, "geschaetzt") == 0) return RP_HK_GESCHAETZT;
    return RP_HK_KEINE;
}

rp_wert_t rp_wert_suchen(const char *id) {
    if (!id) return RP_W_ANZAHL;
    for (int i = 0; i < RP_W_ANZAHL; i++) if (strcmp(id, rp_werte[i].id) == 0) return (rp_wert_t)i;
    return RP_W_ANZAHL;
}

rp_absicht_t rp_absicht_suchen(const char *art) {
    if (!art) return RP_A_ANZAHL;
    for (int i = 0; i < RP_A_ANZAHL; i++) if (strcmp(art, rp_absichten[i].art) == 0) return (rp_absicht_t)i;
    return RP_A_ANZAHL;
}
