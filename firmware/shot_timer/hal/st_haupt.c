// Hauptschleife: Rahmen lesen, entscheiden, zeichnen, senden. Ruft im Leerlauf nur st_atem().
#include "st_fest.h"
#include "st_hal.h"
#include "st_logik.h"

#define EINSCHALTEN_DS 2u          // Ladungspumpe und Versorgung des OLED
#define NEUER_VERSUCH_DS 10u
#define AUFFRISCHEN_DS 100u        // Einstellungen und ganzes Bild neu: heilt, was eine Störung im OLED verstellt hat
#define GUT_GELAUFEN_DS 100u

static st_logik_t logik;
static st_empfaenger_t empfaenger;
static st_rahmen_t rahmen;
static st_oled_t oled;
static st_bild_t bild, gezeigt;
static uint8_t fenster[ST_FENSTER];

static bool anders(void)
{
    const uint8_t *a = (const uint8_t *)&bild, *b = (const uint8_t *)&gezeigt;
    for (uint8_t i = 0; i < sizeof bild; i++)   // SDCC legt die Felder lückenlos ab
        if (a[i] != b[i]) return true;
    return false;
}

static uint8_t kontrast(void) { return (uint8_t)((uint16_t)logik.r.helligkeit * 51u / 20u); }  // 0..100 % -> 0..255

static bool zeigen(bool alles)
{
    if (bild.art == ST_ART_AUS) return !oled.an || st_oled_an(&oled, false);
    st_zeichne(&bild, fenster);
    return st_oled_zeige(&oled, fenster, alles) && (oled.an || st_oled_an(&oled, true));
}

// Befehl vom ESP (st_update.h). Das Schreiben selbst macht der Lader
static void befehl(void)
{
    const uint8_t *k = ST_PROGRAMM, *p = empfaenger.puffer;
    if (p[2] == ST_B_FRAGE) {
        st_antworte(ST_VON_PROGRAMM, ST_E_GUT, 0, &k[ST_K_PRUEFSUMME]);
        // Wer antwortet, kann auch wieder in den Lader wechseln: Das vermerkt er im Flash, danach entfällt die Wartezeit beim Einschalten
        if (k[ST_K_BESTAETIGT] == 0xFFu) st_neustart(ST_G_BESTAETIGEN);
        return;
    }
    bool gleich = true;
    for (uint8_t i = 0; i < 6u; i++) gleich = gleich && p[4u + i] == k[ST_K_LAENGE + i];
    if (gleich || p[2] != ST_B_ANFANG) {
        st_antworte(ST_VON_PROGRAMM, gleich ? ST_E_GLEICH : ST_E_UNPASSEND, 0, &k[ST_K_PRUEFSUMME]);
        return;
    }
    st_antworte(ST_VON_PROGRAMM, ST_E_WECHSELT, 0, &k[ST_K_PRUEFSUMME]);
    if (oled.adresse) {                // Das Glas behält dieses Bild, während der Lader arbeitet
        bild.art = ST_ART_ZUSTAND;
        bild.wort = ST_W_UPDATE;
        bild.laeuft = 0;
        (void)zeigen(true);
    }
    st_neustart(ST_G_LADER);
}

void st_haupt(void)
{
    uint8_t b, versuch = EINSCHALTEN_DS, frisch = AUFFRISCHEN_DS, laeuft = 0;
    st_hal_start();
    st_logik_start(&logik);
    for (;;) {
        st_wdog();
        st_leerlauf();
        while (st_zeichen(&b)) {
            const uint8_t was = st_empfange(&empfaenger, b, &rahmen);
            if (was == ST_KAM_RAHMEN) st_logik_rahmen(&logik, &rahmen);
            if (was == ST_KAM_SPRACHE) logik.sprache = st_sprache(&empfaenger);
            if (was == ST_KAM_BEFEHL) befehl();
            st_atem();
        }
        while (st_zehntel()) {
            st_logik_zehntel(&logik);
            if (versuch) versuch--;
            if (frisch) frisch--;
            if (laeuft < GUT_GELAUFEN_DS && ++laeuft == GUT_GELAUFEN_DS) ST_M_ZAHL_N = 0;  // die Abstürze zählen neu
        }
        st_logik_bild(&logik, &bild);
        st_atem();

        bool neu = false;
        if (oled.adresse && oled.sh1106 != logik.r.sh1106) {
            oled.adresse = 0;
            versuch = 0;
        }
        if (!oled.adresse) {
            if (versuch) continue;
            versuch = NEUER_VERSUCH_DS;
            st_i2c_befreien();
            if (!st_oled_start(&oled, logik.r.sh1106, kontrast())) continue;
            neu = true;
            frisch = AUFFRISCHEN_DS;
        }
        bool gut = true;
        if (oled.kontrast != kontrast()) gut = st_oled_kontrast(&oled, kontrast());
        const bool alles = !frisch;
        if (gut && alles) {
            frisch = AUFFRISCHEN_DS;
            gut = st_oled_auffrischen(&oled);
        }
        if (gut && (neu || alles || anders())) {
            gut = zeigen(alles);
            gezeigt = bild;
        }
        if (!gut) {
            oled.adresse = 0;      // beim nächsten Versuch von vorn
            versuch = NEUER_VERSUCH_DS;
        }
    }
}
