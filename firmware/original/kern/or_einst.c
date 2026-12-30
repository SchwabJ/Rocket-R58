// Einstellungen: Abbild im EEPROM in zwei Kopien mit Version und CRC, dazu die Füllmarke im Ring.
// Aufteilung des EEPROM: 0..95 Kopie A, 96..191 Kopie B (je 92 belegt), 192..255 Ring der Füllmarke (32 Plätze zu 2 Byte).
#include <stddef.h>

#include "or_intern.h"

#ifdef __SDCC
#pragma disable_warning 165   // RR_STROM_GRENZE_MA läuft mit 16-Bit-int über; diesen Schlüssel kennt der Kern nicht
#endif
// Grenzen und Werkswerte aus der einen Liste rr_einst.h (Enum über 16 Bit: SDCC mit --std-c23)
enum {
#define RR_X(k, n, mi, ma, w, e, s) k##_MIN = mi, k##_MAX = ma, k##_WERK = w, k##_SICHER = s,
    RR_EINST_LISTE(RR_X)
#undef RR_X
    OR_GRENZEN_ENDE
};

#define OR_EINST_MAGIE 0x52u      // „R“
#define KOPIE_B 96
#define RING 192
#define RING_PLAETZE 32
#define SPEICHERN_NACH_DS 50      // frühestens 5 s nach der letzten Änderung (rk_kern.c)
#define SPEICHERN_PAUSE_DS 600    // danach 60 s Pause (abgeleitet: schont das EEPROM, falls der ESP dauernd ändert)
#define AUFTRAG_MAX_DS 20         // antwortet die HAL 2 s nicht, gilt das EEPROM als defekt (abgeleitet)

static const int16_t w_grenzen[OR_W_ANZAHL][2] = {
// Kaffee-Soll: höchstens OR_SOLL_KAFFEE_MAX, damit Abstand zu OR_TMAX_KAFFEE bleibt
// Dampf-Soll: OR_SOLL_DAMPF_MAX. Aufheizraten: höchstens das 1,5-Fache des Werkswerts, denn daraus rechnen F08 bis F11
#define OR_X(k) {RR_E_##k##_MIN,                                                                                    \
                 OR_W_##k == OR_W_SOLL_KAFFEE ? OR_SOLL_KAFFEE_MAX :                                                \
                 OR_W_##k == OR_W_SOLL_DAMPF ? OR_SOLL_DAMPF_MAX :                                                  \
                 OR_W_##k == OR_W_RATE_K || OR_W_##k == OR_W_RATE_D ? RR_E_##k##_WERK * 3 / 2 : RR_E_##k##_MAX},
    OR_W_LISTE(OR_X)
    {-32767 - 1, 32767},                      // CRC
    OR_V_LISTE(OR_X)
    {-32767 - 1, 32767},                      // v_pruef
    OR_B_LISTE(OR_X)
#undef OR_X
};
static const int32_t l_grenzen[OR_L_ANZAHL][2] = {
#define OR_X(k) {RR_E_##k##_MIN, RR_E_##k##_MAX},
    OR_L_LISTE(OR_X)
#undef OR_X
};
#define ECO_WERK_MIN 90           // Betriebsanleitung 2020 v7, S. 27. rr_einst.h führt den Wert der Ersatzplatine (30)
static const or_einst_t werk = {  // Werkseinstellungen als fertiges Abbild, ohne Kopf und CRC
#define OR_X(k) RR_E_##k##_WERK,
    .l = {OR_L_LISTE(OR_X)},
#undef OR_X
#define OR_X(k) OR_W_##k == OR_W_ECO_NACH_MIN ? ECO_WERK_MIN : RR_E_##k##_WERK,
    .w = {OR_W_LISTE(OR_X) 0, OR_V_LISTE(OR_X) 0, OR_B_LISTE(OR_X)},
#undef OR_X
};
static const uint8_t schluessel[OR_W_ANZAHL + OR_L_ANZAHL] = {   // Platz = Platz in w, dahinter der in l. Bit 7 = nur in Ruhe änderbar
#define OR_X(k) (uint8_t)(RR_E_##k | (RR_E_##k##_SICHER ? 0x80 : 0)),
    OR_W_LISTE(OR_X)
    0x7F,                                     // CRC: diesen Schlüssel gibt es nicht
    OR_V_LISTE(OR_X)
    0x7F,
    OR_B_LISTE(OR_X)
    OR_L_LISTE(OR_X)
#undef OR_X
};
static_assert(RR_E_ANZAHL < 0x7F, "0x7F ist kein Schlüssel");

or_einst_t or_einst;
int32_t or_info_wert, or_info_min, or_info_max;
uint8_t or_info_ok, or_info_sicher;
OR_NULL uint8_t or_marke_soll;
OR_NULL uint8_t or_marke_ist;
uint8_t or_ee_fehler, or_ee_stand;
uint8_t or_merk_soll, or_merk_ist;
// Mehr als 7 passen nicht in die Marke. F07 fehlt: Am Dampfkessel begrenzt das Sicherheitsventil
const uint8_t or_merk_nr[8] = {0, RR_F_KEIN_ANSTIEG_KAFFEE, RR_F_TROCKEN_KAFFEE, RR_F_TROCKEN_DAMPF, RR_F_UEBERTEMP_KAFFEE,
                               RR_F_UEBERTEMP_DAMPF, RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF};
uint8_t or_ee_adr;
uint8_t or_ee_daten[2];

static_assert(offsetof(or_einst_t, l) == 4, "or_einst_werk() kopiert ab hier");
static_assert(offsetof(or_einst_t, crc) == OR_CRC_BYTES, "CRC liegt wie bis 1.10");
static uint8_t info_index;        // Platz in schluessel
static uint8_t geaendert;         // RAM weicht vom EEPROM (oder vom laufenden Bild) ab
static uint8_t bild[OR_EINST_BYTES];   // Schnappschuss, der gerade geschrieben wird: Änderungen stören ihn nicht
static uint16_t warten_ds;        // bis zum nächsten Speichern
static OR_NULL uint8_t schritt;           // 0 = kein Speichern; sonst laufendes Wort + 1
static uint8_t naechste_b;        // 1 = Kopie B ist die ältere und wird als nächste beschrieben
static uint8_t ring_platz;        // nächster freier Platz
static uint8_t ring_folge;
static uint8_t ring_neu;          // so viele Plätze sind noch neu zu schreiben, weil das EEPROM Fremdes enthielt
static uint8_t auftrag;           // 0 keiner, 1 Einstellung, 2 Marke
static uint8_t auftrag_ds;
static uint8_t marke_schreibt;    // Inhalt, der gerade geschrieben wird

static uint16_t einst_crc(void)
{
    const uint8_t *p = (const uint8_t *)&or_einst;
    uint16_t c = 0xFFFF;
    uint8_t i;
    for (i = 0; i < OR_CRC_BYTES; i++) c = or_crc16(c, p[i]);
    return c;
}

static uint16_t v_pruef(void) { return (uint16_t)~(uint16_t)(OR_W(VORBRUEHEN_AN) + OR_W(VORBRUEHEN_MS) + OR_W(VORBRUEHEN_PAUSE)); }

static uint16_t b_pruef(void) { return or_einst.crc + (uint16_t)OR_W(LECK_AN); }

static void crc_neu(void)
{
    or_einst.crc = einst_crc();
    or_einst.v_pruef = v_pruef();
    or_einst.b_pruef = b_pruef();
}

// Frist ab der ersten Änderung, damit dauernde Änderungen das Speichern nicht endlos hinausschieben
static void geaendert_melden(void)
{
    if (!geaendert && warten_ds < SPEICHERN_NACH_DS) warten_ds = SPEICHERN_NACH_DS;
    geaendert = or_anzeige_einst = 1;
}

int8_t or_takt_korrektur(void) { return (int8_t)OR_W(TAKT_KORREKTUR); }
uint8_t or_einst_crc_ok(void) { return einst_crc() == or_einst.crc && or_einst.b_pruef == b_pruef(); }

void or_einst_werk(void) OR_STAPEL
{
    uint8_t i = 4;                            // nach der Folge: Sie bleibt, denn sie sagt beim nächsten Start, welche Kopie die jüngere ist
    or_einst.magie = OR_EINST_MAGIE;
    or_einst.layout = OR_EINST_LAYOUT;
    do ((uint8_t *)&or_einst)[i] = ((const uint8_t *)&werk)[i];
    while (++i < OR_EINST_BYTES);
    crc_neu();
    geaendert_melden();
}

// Wert und Grenzen eines Platzes nach or_info_*
static void platz_laden(uint8_t i)
{
    const int16_t *g;
    const int32_t *h;
    if (i < OR_W_ANZAHL) {
        g = w_grenzen[i];
        or_info_wert = or_einst.w[i];
        or_info_min = g[0];
        or_info_max = g[1];
        return;
    }
    i -= OR_W_ANZAHL;
    h = l_grenzen[i];
    or_info_wert = or_einst.l[i];
    or_info_min = h[0];
    or_info_max = h[1];
}

static uint8_t werte_ok(void)
{
    uint8_t i;
    for (i = 0; i < OR_W_ANZAHL + OR_L_ANZAHL; i++) {
        platz_laden(i);
        if (or_info_wert < or_info_min || or_info_wert > or_info_max) return 0;
    }
    return 1;
}

static uint8_t kopie_leer;
static uint8_t kopie_laden(uint8_t ab)   // 1 = gültig und in or_einst
{
    uint8_t *p = (uint8_t *)&or_einst;
    uint8_t i, b;
    kopie_leer = 1;
    for (i = 0; i < OR_EINST_BYTES; i++) {
        b = or_eeprom_lesen((uint8_t)(ab + i));
        if (b != 0xFF) kopie_leer = 0;
        p[i] = b;
    }
    if (or_einst.magie != OR_EINST_MAGIE || or_einst.layout != OR_EINST_LAYOUT || einst_crc() != or_einst.crc) return 0;
    if (or_einst.b_pruef != b_pruef()) OR_W(LECK_AN) = 0;   // bis 1.20, auch wenn sie zuletzt gespeichert hat. Vor den Anpassungen: Sie ändern v_pruef
    // Abbild einer älteren Fassung anpassen, sonst gingen alle Einstellungen verloren: Kaffee-Soll über der Grenze, bis 1.10 Heizsumme 0
    if (OR_W(SOLL_KAFFEE) > OR_SOLL_KAFFEE_MAX) OR_W(SOLL_KAFFEE) = OR_SOLL_KAFFEE_MAX;
    if (OR_W(HEIZ_SUMME) == 0) OR_W(HEIZ_SUMME) = RR_E_HEIZ_SUMME_WERK;
    if (or_einst.v_pruef != v_pruef()) {      // bis 1.10 leer
        OR_W(VORBRUEHEN_AN) = 0;
        OR_W(VORBRUEHEN_MS) = RR_E_VORBRUEHEN_MS_WERK;
        OR_W(VORBRUEHEN_PAUSE) = RR_E_VORBRUEHEN_PAUSE_WERK;
    }
    crc_neu();
    return werte_ok();
}

// Ringplatz: Byte 0 = Folge 16..239, Byte 1 = ~Folge XOR Inhalt. Inhalt = Füllmarke + 4 × gemerkter Fehler (0..31), ab 16 mit 0xE0
// ergänzt: So liegt er nie bei 16..239, und ein halb geschriebener Platz (Byte 1 = 0xFF, Inhalt = Folge) oder ein leerer ist nie gültig.
static uint8_t ring_lesen_marke;
static uint8_t ring_lesen_muell;   // 1 = weder leer noch gültig
static uint8_t ring_lesen(uint8_t platz)   // Folge oder 0 = ungültig
{
    uint8_t a = (uint8_t)(RING + ((platz & (RING_PLAETZE - 1)) << 1));
    uint8_t f = or_eeprom_lesen(a), m = or_eeprom_lesen((uint8_t)(a + 1));
    ring_lesen_muell = f != 0xFF || m != 0xFF;
    if (ring_lesen_muell) kopie_leer = 0;
    m = (uint8_t)(m ^ (uint8_t)~f);
    if (f < 16 || f > 239 || (uint8_t)(m + 16) >= 32) return 0;
    ring_lesen_marke = m & 0x1F;       // nie 0xFF, das heißt in marke_init() „noch keine“
    ring_lesen_muell = 0;
    return f;
}
static uint8_t folge_nach(uint8_t f) { return f >= 239 ? 16 : (uint8_t)(f + 1); }

static void marke_init(uint8_t fremd)
{
    uint8_t i, f, d, muell = 0;
    ring_neu = 0;
    kopie_leer = 1;
    ring_platz = 0;
    ring_folge = 16;
    or_marke_ist = 0xFF;
    for (i = 0; i < RING_PLAETZE; i++) {
        f = ring_lesen(i);
        muell += ring_lesen_muell;
        if (f == 0) continue;
        // Der jüngste gilt. Alle Folgen liegen höchstens 32 auseinander, ein defekter Platz dazwischen stört nicht
        d = (uint8_t)(f - ring_folge);
        if (f < ring_folge) d += 224;                          // Folge läuft von 239 nach 16 über
        if (or_marke_ist != 0xFF && d >= 112) continue;
        or_marke_ist = ring_lesen_marke;
        ring_platz = (uint8_t)((i + 1) & (RING_PLAETZE - 1));
        ring_folge = folge_nach(f);
    }
    // Neues EEPROM: Kessel gilt als nie gefüllt. Unlesbarer Ring: vorsichtig wie „war voll“ (nur kurze Füllzeit).
    if (or_marke_ist == 0xFF) or_marke_ist = kopie_leer ? OR_M_LEER : OR_M_VOLL;
    or_merk_soll = or_merk_ist = fremd ? 0 : or_marke_ist >> 2;
    or_marke_soll = or_marke_ist &= 3;
    // Fremder Inhalt (Einstellungen ungültig, oder mehr als der eine Platz, den ein Stromausfall halb schreiben kann): Reste
    // können zufällig gültig aussehen. „Nie gefüllt“ gilt dann nicht, und jeder Platz wird neu geschrieben, bevor geheizt,
    // gefüllt oder eine Einstellung gespeichert wird. Bricht das ab, beginnt es beim nächsten Start von vorn.
    if ((fremd || muell > 1) && OR_WACHT(OR_P_FREMD)) {
        if (or_marke_soll == OR_M_LEER) or_marke_soll = OR_M_VOLL;
        or_marke_ist = 0xFF;
        ring_neu = RING_PLAETZE;
        ring_platz = 0;
        ring_folge = 16;
    }
}

void or_einst_init(void)
{
    uint8_t a_ok, b_ok, leer;
    uint16_t fa;
    or_ee_fehler = 0;
    auftrag = 0;
    auftrag_ds = 0;
    schritt = 0;
    geaendert = 0;
    warten_ds = 0;
    a_ok = kopie_laden(0);
    fa = or_einst.folge;
    leer = kopie_leer;
    b_ok = kopie_laden(KOPIE_B);
    leer = leer && kopie_leer;
    or_ee_stand = (uint8_t)((a_ok ? 0 : 1) | (b_ok ? 0 : 2));
    naechste_b = 0;
    if (a_ok && (!b_ok || (int16_t)(fa - or_einst.folge) > 0)) {
        (void)kopie_laden(0);
        naechste_b = 1;
    } else if (!b_ok) {
        or_einst.folge = 0;
        or_einst_werk();
        if (!leer && OR_WACHT(RR_F_EINSTELLUNGEN)) or_fehler(RR_F_EINSTELLUNGEN, 1);   // es gab Einstellungen, keine ist gültig
    }
    marke_init(!a_ok && !b_ok && !leer);
}

void or_einst_info(uint16_t s)
{
    uint8_t i;
    or_info_ok = 0;
    or_info_wert = or_info_min = or_info_max = 0;
    if (s >= RR_E_ANZAHL) return;
    for (i = 0; i < OR_W_ANZAHL + OR_L_ANZAHL; i++)
        if ((schluessel[i] & 0x7F) == (uint8_t)s) {
            platz_laden(i);
            or_info_sicher = schluessel[i] & 0x80;
            info_index = i;
            or_info_ok = 1;
            return;
        }
}

uint8_t or_einst_schreiben(uint16_t s, int32_t wert)
{
    or_einst_info(s);
    if (!or_info_ok) return RR_UNBEKANNT;
    if (wert < or_info_min || wert > or_info_max) return RR_GRENZE;
    if (or_ende) return RR_FALSCHER_ZUSTAND;  // gleich startet der Chip neu
    // Die Wasserquelle lässt sich laut Betriebsanleitung auch im Betrieb wählen, solange keine Pumpe läuft
    if (or_info_sicher && or_zustand != RR_Z_STANDBY && (or_zustand != RR_Z_FEHLER || (uint8_t)s == RR_E_KENNLINIE_BELEGT) &&
        !((uint8_t)s == RR_E_WASSERQUELLE && or_betrieb() && !or_bezug && !or_fuellt))
        return RR_FALSCHER_ZUSTAND;           // die Freigabe zum Heizen und Füllen gibt es nur im Standby, ohne anstehenden Fehler
    if (wert == or_info_wert) return RR_OK;   // nichts zu speichern
    if (info_index >= OR_W_ANZAHL) or_einst.l[info_index - OR_W_ANZAHL] = wert;
    else or_einst.w[info_index] = (int16_t)wert;
    or_info_wert = wert;
    crc_neu();
    geaendert_melden();
    return RR_OK;
}

uint8_t or_ring_offen(void) { return or_marke_soll != or_marke_ist || or_merk_soll != or_merk_ist; }

uint8_t or_einst_fertig(void)
{
    warten_ds = 0;
    return !geaendert && !schritt && !or_ring_offen();
}

void or_ee_100ms(void)
{
    if (warten_ds) warten_ds--;
    // Auftrag nicht bestätigt oder Marke trotz ruhender Lasten nie abgeholt
    if (!auftrag && (!or_ring_offen() || (or_aus & OR_A_LASTEN))) auftrag_ds = 0;
    else if (++auftrag_ds > AUFTRAG_MAX_DS) {
        auftrag = 0;
        auftrag_ds = 0;
        or_ee_fehler = 1;
        or_ee_stand |= 4;
    }
}

// Reihenfolge je Kopie: Kopf ungültig, alle Wörter samt CRC, zuletzt der Kopf. Bricht der Strom ab, ist die beschriebene
// Kopie sicher ungültig und die andere unberührt.
uint8_t or_eeprom_auftrag(void)
{
    uint8_t n, i;
    if (auftrag || or_ee_fehler || (or_aus & OR_A_LASTEN)) return 0;
    auftrag_ds = 0;
    if (or_ring_offen()) {
        marke_schreibt = (uint8_t)(or_marke_soll + (or_merk_soll << 2));
        if (marke_schreibt >= 16) marke_schreibt |= 0xE0;
        or_ee_adr = (uint8_t)(RING + (ring_platz << 1));
        or_ee_daten[0] = ring_folge;
        or_ee_daten[1] = (uint8_t)((uint8_t)~ring_folge ^ marke_schreibt);
        auftrag = 2;
        return 1;
    }
    if (schritt == 0) {
        if (!geaendert || warten_ds || (or_verriegelt & OR_BIT32(RR_F_EINSTELLUNGEN))) return 0;   // F22: erst nach dem Quittieren wieder
        or_einst.folge++;
        crc_neu();
        for (i = 0; i < OR_EINST_BYTES; i++) bild[i] = ((const uint8_t *)&or_einst)[i];
        geaendert = 0;
        schritt = 1;
    }
    n = (uint8_t)(schritt - 1);                         // 0 = Kopf löschen, 1..45 Wörter, 46 = Kopf schreiben
    if (n == OR_EINST_BYTES / 2) n = 0;
    n = (uint8_t)(n << 1);
    or_ee_adr = (uint8_t)((naechste_b ? KOPIE_B : 0) + n);
    or_ee_daten[0] = bild[n];
    or_ee_daten[1] = bild[(uint8_t)(n + 1)];
    if (schritt == 1) or_ee_daten[0] = or_ee_daten[1] = 0xFF;
    auftrag = 1;
    return 1;
}

void or_eeprom_fertig(uint8_t ok)
{
    uint8_t a = auftrag;
    auftrag = 0;
    if (!ok) {
        or_ee_fehler = 1;
        or_ee_stand |= 4;
        schritt = 0;
        geaendert = 1;
        // Verbrauchter Platz im Ring: der nächste Versuch nimmt den nächsten. Steht dort noch ein gültiger alter Eintrag, bleibt es bei
        // diesem Platz und F22, denn später könnte er als der jüngste gelten
        if (a == 2 && !ring_lesen(ring_platz)) ring_platz = (uint8_t)((ring_platz + 1) & (RING_PLAETZE - 1));
        return;
    }
    if (a == 2) {
        if (ring_neu) ring_neu--;
        or_marke_ist = ring_neu ? 0xFF : marke_schreibt & 3;
        or_merk_ist = (marke_schreibt & 0x1F) >> 2;
        ring_platz = (uint8_t)((ring_platz + 1) & (RING_PLAETZE - 1));
        ring_folge = folge_nach(ring_folge);
    } else if (a == 1 && schritt) {
        a = naechste_b ? 2 : 1;
        or_ee_stand |= a;                     // der Kopf ist gelöscht, die Kopie gilt erst wieder nach dem letzten Wort
        if (++schritt > OR_EINST_BYTES / 2 + 1) {
            or_ee_stand &= (uint8_t)~a;
            schritt = 0;
            naechste_b = !naechste_b;
            warten_ds = SPEICHERN_PAUSE_DS;
        }
    }
}
