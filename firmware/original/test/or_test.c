// Host-Tests des Regelkerns der Originalplatine. Aufruf: ./or_test [Spur [Zufall 0/1 [Takte]]]. Mit Spur schreibt er nur die
// Eingaben und Ausgaben eines Regelkreislaufs für den Nachlauf im S08-Simulator (s08_nachlauf.c).
#include <stdlib.h>

#include "n_platine.h"
#include "sim.h"
#define OR_NTC_NUR_WERTE
#include "or_ntc_tabelle.h"

#include "hd_werte.h"

#define EE_WORTE (OR_EINST_BYTES / 2 + 1)   // so viele Wörter schreibt ein Speichern: erst den Kopf löschen, zuletzt den Kopf

static int geprueft, fehler;
#define PRUEF(b)                                                                                                    \
    do {                                                                                                            \
        geprueft++;                                                                                                 \
        if (!(b)) {                                                                                                 \
            fehler++;                                                                                               \
            printf("  FEHLER %s:%d: %s (Zustand %d, Fehler %08x)\n", __FILE__, __LINE__, #b, or_zustand,             \
                   (unsigned)or_verriegelt);                                                                        \
        }                                                                                                           \
    } while (0)
#define PRUEF_GL(a, b)                                                                                              \
    do {                                                                                                            \
        long a_ = (long)(a), b_ = (long)(b);                                                                        \
        geprueft++;                                                                                                 \
        if (a_ != b_) {                                                                                             \
            fehler++;                                                                                               \
            printf("  FEHLER %s:%d: %s = %ld, erwartet %ld\n", __FILE__, __LINE__, #a, a_, b_);                     \
        }                                                                                                           \
    } while (0)

// Nach jedem Ablauf: keine Invariante verletzt, kein Rahmen falsch, STATUS lückenlos, Watchdog immer frei
static void ablauf_sauber(int zeile)
{
    geprueft++;
    if (S.inv || S.rahmen_falsch || S.wd_fehlt || S.st_luecke > 110) {
        fehler++;
        printf("  FEHLER Zeile %d: Invarianten %ld (%s), falsche Rahmen %ld, Watchdog %ld, STATUS-Lücke %u ms\n", zeile, S.inv,
               S.inv_text ? S.inv_text : "-", S.rahmen_falsch, S.wd_fehlt, S.st_luecke);
    }
}
#define SAUBER() ablauf_sauber(__LINE__)

static double tk(void) { return S.m.tw[0]; }
static double td(void) { return S.m.tw[1]; }

static void kalt(double pegel)
{
    sim_neu(20, 20, pegel);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
}
// Betriebswarm nach Netz-Ein: spart das Aufheizen, wo es nicht um das Aufheizen geht
static void warm(void)
{
    sim_neu(93, 122, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
}
static bool bis_bereit(void)
{
    sim_start(1);
    return SIM_BIS(or_zustand == RR_Z_BEREIT, 1500);
}

// ------------------------------------------------------------------ Rechnen
static void test_rechnen(void)
{
    printf("Rechnen: Kennlinie, CRC, Grenzen, PID-Extremwerte\n");
    // Kennlinie über den Weg durch den Kern gegen die Formel
    double schlimm = 0, arbeit = 0;              // ganzer Bereich, Arbeitsbereich bis zur festen Abschaltgrenze
    sim_neu(20, 20, 1.4);
    S.m.rauschen = 0;
    sim_start(4);
    for (int t10 = 50; t10 <= 1400; t10 += 13) {
        for (int i = 0; i < 2; i++) S.m.tw[i] = S.m.ts[i] = t10 / 10.0;
        S.m.verlust[0] = S.m.verlust[1] = 0;
        S.m.tau_fuehler = 1e9;
        sim(6);
        for (int i = 0; i < 2; i++) {
            double f = fabs(or_t[i] / 100.0 - t10 / 10.0);
            if (t10 >= 500) schlimm = fmax(schlimm, f);
            if (t10 >= 850 && t10 <= (i == KAFFEE ? OR_TMAX_KAFFEE : OR_TMAX_DAMPF) / 10) arbeit = fmax(arbeit, f);
        }
        if (or_verriegelt) (void)befehl(RR_B_QUITTIEREN, 0);
    }
    printf("  größte Abweichung der Kennlinie 50…140 °C mit 12-Bit-Stufen: %.3f K, im Arbeitsbereich %.3f K\n", schlimm, arbeit);
    PRUEF(arbeit < 0.06);
    PRUEF(schlimm < 0.20);                       // Kaffeefühler über 130 °C: sehr niederohmig, dort heizt längst nichts mehr
    uint8_t puffer[64];
    for (int k = 0; k < 2000; k++) {
        size_t n = (size_t)(rand() % 64);
        uint16_t c = 0xFFFF;
        for (size_t i = 0; i < n; i++) c = or_crc16(c, puffer[i] = (uint8_t)rand());
        if (c != rr_crc16(puffer, n)) {
            PRUEF(!"CRC weicht ab");
            break;
        }
    }
    geprueft++;
    // Alle Schlüssel: bekannte mit denselben Grenzen und Werkswerten wie rr_einst.h, alle anderen sauber „unbekannt“
    sim_neu(20, 20, 1.4);
    sim_start(4);
    sim(1.5);
    int bekannt = 0;
    for (uint16_t s = 0; s < RR_E_ANZAHL + 3; s++) {
        PRUEF(einst_lesen(s));
        if (S.ew.ergebnis == RR_UNBEKANNT) {
            PRUEF(S.ew.wert == 0 && S.ew.min == 0 && S.ew.max == 0);
            PRUEF_GL(einst(s, 0), RR_UNBEKANNT);
            continue;
        }
        bekannt++;
        const rr_einst_info_t *x = rr_einst_info(s);
        // enger als die gemeinsame Liste: Sollwerte wegen F04 und des Sicherheitsventils, Aufheizraten wegen F08 bis F11
        int32_t max = !x ? 0 : s == RR_E_SOLL_KAFFEE ? OR_SOLL_KAFFEE_MAX : s == RR_E_SOLL_DAMPF ? OR_SOLL_DAMPF_MAX :
                      s == RR_E_RATE_K || s == RR_E_RATE_D ? x->werk * 3 / 2 : x->max;
        PRUEF(x && S.ew.min == x->min && S.ew.max == max && S.ew.wert == (s == RR_E_ECO_NACH_MIN ? 90 : x->werk));
        PRUEF_GL(einst(s, x->min - 1), RR_GRENZE);
        PRUEF_GL(einst(s, max + 1), RR_GRENZE);
        PRUEF_GL(einst(s, max), RR_OK);
        PRUEF_GL(einst(s, x->min), RR_OK);
    }
    PRUEF_GL(bekannt, OR_W_ANZAHL + OR_L_ANZAHL - 2);   // die Plätze der CRC und von v_pruef sind keine Schlüssel
    printf("  %d von %d Schlüsseln bekannt, der Rest antwortet UNBEKANNT\n", bekannt, RR_E_ANZAHL);
    SAUBER();
    // Extreme Regelparameter und Temperatursprünge: UBSan findet Überläufe in 32 Bit
    for (int v = 0; v < 4; v++) {
        warm();
        ee_einst(RR_E_K_KP, v & 1 ? 200000 : 10);
        ee_einst(RR_E_K_KI, v & 2 ? 20000 : 0);
        ee_einst(RR_E_K_KD, 2000000);
        ee_einst(RR_E_D_KP, 200000);
        ee_einst(RR_E_D_KI, 20000);
        ee_einst(RR_E_D_KD, v & 1 ? 2000000 : 0);
        sim_start(1);
        for (int i = 0; i < 40; i++) {
            S.adc_zwang[0] = 700 + rand() % 63000;
            S.adc_zwang[1] = 700 + rand() % 63000;
            sim(0.7);
            if (or_verriegelt) or_verriegelt = 0;   // hier zählt nur das Rechnen
            if (!or_betrieb()) (void)befehl(RR_B_EIN, 0);
            PRUEF(or_stell[0] <= 100 && or_stell[1] <= 100 - or_stell[0]);
        }
    }
}

// ------------------------------------------------------------------ Protokoll
static void test_protokoll(void)
{
    printf("Protokoll: Pflichten der Originalplatine, Rahmen gegen rr_protokoll.c\n");
    // 1. STATUS ab dem Start alle 100 ms, auch wenn der ESP nie etwas sagt; der Erkenner des ESP (n_platine.c) hört ihn
    warm();
    S.s3 = false;
    static nsw_t sw;
    nsw_init(&sw, false, NULL, NULL);
    nsw_versorgung(&sw, true);
    sim_start(1);
    sim_schritt();
    PRUEF_GL(S.st_n, 1);   // sofort im ersten Takt
    sim(9.99);
    PRUEF_GL(S.st_n, 100);
    PRUEF_GL(S.st_luecke, 100);
    PRUEF_GL(S.ha_n + S.ant_n + S.ew_n, 0);
    PRUEF(!(S.st.flags & RR_FL_VERBINDUNG));
    PRUEF_GL(S.rahmen_falsch, 0);
    // Erkennung: dieselben Bytes in den Erkenner. sim() leert den Ring selbst, darum hier ein eigener Lauf
    uint32_t t0 = S.jetzt;
    int64_t erkannt = -1;
    for (int i = 0; i < 100; i++) {
        or_ein.jetzt_ms = S.jetzt;
        (void)or_takt();
        int16_t b;
        while ((b = or_senden()) >= 0) (void)nsw_byte(&sw, (uint8_t)b, S.jetzt);
        if (erkannt < 0 && sw.sprache == NSW_EIGEN) erkannt = S.jetzt - t0;
        S.jetzt += 10;
    }
    printf("  der ESP erkennt die eigene Software nach %d ms\n", (int)erkannt);
    PRUEF(erkannt >= 0 && erkannt <= 300);

    // 2. Felder, die es nicht gibt, sind ungültig statt ersetzt
    warm();
    sim_start(1);
    sim(3);
    const rr_status_t *s = &S.st;
    PRUEF(s->t_ntc3 == RR_T_UNGUELTIG && s->t_platine == RR_T_UNGUELTIG && s->strom_maschine_ma == RR_U16_UNGUELTIG);
    PRUEF(s->druck[0] == RR_T_UNGUELTIG && s->druck[1] == RR_T_UNGUELTIG && s->druck[2] == RR_T_UNGUELTIG);
    PRUEF(s->leck == RR_S_AUS && s->waage_cg == INT32_MIN && s->pumpe_pwm == 0xFF && s->sonde_tank == RR_S_AUS);
    PRUEF(abs(s->t_kaffee - 9300) < 30 && abs(s->t_dampf - 12200) < 30 && s->sonde_kessel == RR_S_NASS);
    PRUEF_GL(befehl(RR_B_ANZEIGE_LICHT, 63 | 10 << 8 | RR_LED_AN << 16), RR_OK);
    sim(0.3);
    PRUEF(!(s->ausgaenge & 0xC0) && (or_aus & OR_A_LAMPE));   // Lampe nicht als Lebenszeichen melden
    PRUEF((s->flags & (RR_FL_KENNLINIE | RR_FL_VERBINDUNG | RR_FL_SELBSTTEST_OK)) ==
          (RR_FL_KENNLINIE | RR_FL_VERBINDUNG | RR_FL_SELBSTTEST_OK));
    PRUEF(!(s->flags & (RR_FL_EINRICHTUNG | RR_FL_SERVICE)));
    double r = OR_NTC_R25_KAFFEE * exp(OR_NTC_B_KAFFEE * (1 / (93 + 273.15) - 1 / 298.15));
    PRUEF(fabs(S.r.r_ntc[0] / r - 1) < 0.01 && S.r_n >= 4);

    // 3. HALLO: Antwort mit Kennung, dann ANTWORT
    S.ant_n = 0;
    uint8_t nutz[16];
    s3_senden(RR_HALLO, nutz, rr_pack_hallo(1, nutz));
    sim_schritt();
    PRUEF_GL(S.ha_n, 1);
    PRUEF_GL(S.ha_laenge, 11);
    PRUEF(S.ha.geraet == RR_G_ORIGINALPLATINE && S.ha.protokoll == RR_VERSION && S.ha.reset_ursache == 1 &&
          S.ha.fw_version == OR_FW_VERSION && S.ha.bild_crc == 0);
    hd_werte();                                    // aus dem Kopf des Programms, sobald es einen hat
    s3_senden(RR_HALLO, nutz, rr_pack_hallo(1, nutz));
    sim_schritt();
    PRUEF(S.ha_n == 2 && S.ha.fw_version == 0x0203 && S.ha.bild_crc == 0x89ABCDEFu);
    memset(&or_hd, 0, sizeof(or_hd));
    PRUEF(S.ant_n == 2 && S.ant.auf_typ == RR_HALLO && S.ant.ergebnis == RR_OK);

    // 4. Wiederholter Befehl mit gleicher Folge wird nur einmal ausgeführt; HALLO löscht das Gedächtnis
    PRUEF_GL(befehl(RR_B_ECO, 1), RR_OK);
    PRUEF_GL(or_zustand, RR_Z_ECO);
    S.folge = (uint8_t)(S.befehl_folge - 1);
    PRUEF_GL(befehl(RR_B_ECO, 1), RR_OK);          // erneut ausgeführt wäre FALSCHER_ZUSTAND
    PRUEF_GL(befehl(RR_B_ECO, 1), RR_FALSCHER_ZUSTAND);
    S.folge = (uint8_t)(S.befehl_folge - 1);
    s3_senden(RR_HALLO, nutz, rr_pack_hallo(1, nutz));
    sim_schritt();
    S.folge = (uint8_t)(S.befehl_folge - 1);
    PRUEF_GL(befehl(RR_B_ECO, 0), RR_OK);

    // 5. Nicht unterstützte Befehle und falsche Längen
    int nein[] = {RR_B_SPUELEN, RR_B_ENTKALKEN, RR_B_EINRICHTUNG, RR_B_EINGABE,
                  RR_B_TARA,    RR_B_ABSTIMMEN, 0, 77, 255};
    for (size_t i = 0; i < sizeof(nein) / sizeof(*nein); i++) PRUEF_GL(befehl((uint8_t)nein[i], 1), RR_UNBEKANNT);
    PRUEF_GL(befehl(RR_B_ZEIT, 1766400000), RR_OK);
    PRUEF_GL(befehl(RR_B_ABBRUCH, 0), RR_OK);
    memset(nutz, 1, sizeof(nutz));
    int n = S.ant_n;
    s3_senden(RR_BEFEHL, nutz, 4);
    sim_schritt();
    PRUEF(S.ant_n == n + 1 && S.ant.ergebnis == RR_ABGELEHNT);
    s3_senden(RR_HALLO, nutz, 3);
    sim_schritt();
    PRUEF(S.ant_n == n + 2 && S.ant.ergebnis == RR_ABGELEHNT);
    s3_senden(0x44, nutz, 3);
    s3_senden(RR_STATUS, nutz, 3);                 // Echo der eigenen Richtung
    s3_senden(RR_EINST_LESEN, nutz, 5);
    sim_schritt();
    PRUEF_GL(S.ant_n, n + 2);
    SAUBER();

    // Shot-Timer: genau ein Byte wird durchgereicht und quittiert, andere Längen weder noch
    int vorher = S.ant_n;
    for (int b = 0; b < 256; b++) {
        s3_senden(RR_MINI, (uint8_t[]){(uint8_t)b}, 1);
        sim_schritt();
        PRUEF(S.mini_n == b + 1 && S.mini == b && S.ant_n == vorher + b + 1);
    }
    s3_senden(RR_MINI, NULL, 0);
    s3_senden(RR_MINI, nutz, 2);
    sim_schritt();
    PRUEF(S.mini_n == 256 && S.ant_n == vorher + 256);
    SAUBER();

    // Diagnose: Werte der HAL, Zähler des Kerns, der längste Takt gilt je Abfrage
    hd_werte();
    uint16_t alt = or_hd.fehler_esp;
    s3_senden(RR_DIAG_LESEN, NULL, 0);
    sim_schritt();
    PRUEF(S.diag_n == 1 && S.diag.srs == 0x82 && S.diag.grund == 4 && S.diag.abschaltungen == 3 && S.diag.fehler_esp == alt &&
          S.diag.fehler_anzeige == 0x0304 && S.diag.takt_max_us == 0x1234 && S.diag.stapel_frei == 0x0156 && S.diag.icstrm == 0x66 &&
          S.diag.ftrim == 1 && S.diag.lader == 2 && S.diag.fsec == 0xFE && S.diag.fprot == 0x7F && S.diag.uuid[0] == 0xA0 &&
          S.diag.uuid[7] == 0xA7);
    PRUEF_GL(S.diag.eeprom, 8 | 2);                // Korrektur verworfen; es gibt erst eine Kopie der Einstellungen
    or_hd.korrektur_aus = 0;
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9350), RR_OK);
    sim(8);
    s3_senden(RR_DIAG_LESEN, NULL, 0);
    sim_schritt();
    PRUEF(S.diag_n == 2 && S.diag.eeprom == 0 && S.diag.takt_max_us == 0);
    S.ee_defekt = true;
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9300), RR_OK);
    sim(70);
    s3_senden(RR_DIAG_LESEN, NULL, 0);
    sim_schritt();
    PRUEF(S.diag.eeprom & 4);
    S.ee_defekt = false;
    // Längster Rahmen kommt an, ein Byte mehr wird verworfen und gezählt, Prüfsummenfehler und Abbruch ebenso
    {
        uint8_t lang[RR_LEITUNG_MAX], inhalt[RR_ANZ_ROH_MAX + 1];
        memset(inhalt, 0x31, sizeof(inhalt));
        uint8_t gut = or_rahmen_esp;
        S.s3 = false;
        or_hd.fehler_esp = 0;
        for (int mehr = 0; mehr < 2; mehr++) {
            size_t l = rr_rahmen_bauen(0x7E, 7, inhalt, RR_ANZ_ROH_MAX + (size_t)mehr, lang);   // unbekannter Typ: zählt als gültig, ändert nichts
            for (size_t i = 0; i < l; i++) or_empfang(lang[i]);
            PRUEF((uint8_t)(or_rahmen_esp - gut) == 1 && or_hd.fehler_esp == mehr);
        }
        size_t l = rr_rahmen_bauen(RR_HERZ, 7, NULL, 0, lang);
        lang[2] ^= 4;
        for (size_t i = 0; i < l; i++) or_empfang(lang[i]);
        PRUEF_GL(or_hd.fehler_esp, 2);
        or_empfang(5);
        or_empfang(0);
        PRUEF_GL(or_hd.fehler_esp, 3);
        or_hd.fehler_esp = 65535;
        or_empfang(5);
        or_empfang(0);
        PRUEF_GL(or_hd.fehler_esp, 65535);
        S.s3 = true;
    }
    memset(&or_hd, 0, sizeof(or_hd));

    // 6. Alle 70 Schlüssel am Stück lesen, wie es n_regel.c nach HALLO tut, neben STATUS, ROH und Ereignissen
    for (uint16_t k = 0; k < RR_E_ANZAHL; k++) PRUEF(einst_lesen(k));
    SAUBER();

    // 7. Zufällige und verfälschte Rahmen: angenommen genau dann, wenn die Vorlage sie annimmt
    static rr_empfang_t vor;
    rr_empfang_init(&vor);
    or_empfang(0);
    int gut = 0, schlecht = 0, anders = 0;
    for (int k = 0; k < 60000; k++) {
        uint8_t aus[RR_LEITUNG_MAX], ein[32];
        size_t nn = (size_t)(rand() % 20);
        for (size_t i = 0; i < nn; i++) ein[i] = (uint8_t)(rand() % 3 ? rand() : 0);
        uint8_t typ = (uint8_t)(rand() % 3 ? RR_HERZ : 0x40 + rand() % 32);
        size_t l = rr_rahmen_bauen(typ, (uint8_t)k, ein, nn, aus);
        int art = rand() % 4;
        if (art == 1) aus[(size_t)rand() % l] ^= (uint8_t)(1u << (rand() % 8));
        if (art == 2) l = (size_t)rand() % l;
        if (art == 3) aus[(size_t)rand() % l] = 0;
        bool a = false;
        or_verbunden = 0;
        for (size_t i = 0; i < l; i++)
            if (rr_empfang_byte(&vor, aus[i]) && vor.typ < 0x80) a = true;
        or_verbunden = 0;
        for (size_t i = 0; i < l; i++) or_empfang(aus[i]);
        if ((or_verbunden != 0) != a) anders++;
        if (a) gut++;
        else schlecht++;
        while (or_senden() >= 0) {}
    }
    printf("  60.000 Rahmen: %d gültig, %d ungültig, abweichend beurteilt %d\n", gut, schlecht, anders);
    PRUEF(gut > 10000 && schlecht > 10000);
    PRUEF_GL(anders, 0);

    // 8. Leitung voll: nimmt niemand Bytes ab, läuft der Kern weiter und sendet danach wieder ganze Rahmen
    warm();
    sim_start(1);
    sim(2);
    for (int i = 0; i < 500; i++) {
        or_ein.jetzt_ms = S.jetzt;
        (void)or_takt();
        S.jetzt += 10;
    }
    S.st_zeit = S.jetzt;
    sim(2);
    SAUBER();
}

// ------------------------------------------------------------------ Abläufe
// 20 volle Blöcke lang: immer eine Heizung 2,9 bis 3,0 s, dann die andere
static bool wechselt_alle_3s(void)
{
    uint8_t vor = S.aus & (OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF), letzte = 0;
    int n = 0, bloecke = 0;
    for (int i = 0; i < 6600 && bloecke < 21; i++) {
        sim_schritt();
        uint8_t h = S.aus & (OR_A_SSR_KAFFEE | OR_A_SSR_DAMPF);
        if (h) n++;
        if (h != vor && vor) {
            if (bloecke++ > 0 && (n < 290 || n > 300 || vor == letzte)) return false;
            letzte = vor;
            n = 0;
        }
        vor = h;
    }
    return bloecke == 21;
}
static void test_aufheizen(void)
{
    printf("Erstfüllung, Aufheizen, Regelgüte, Bezug\n");
    kalt(0.3);   // Dampfkessel fast leer, EEPROM ohne Füllmarke
    sim_start(1);
    sim(1.2);
    PRUEF_GL(or_zustand, RR_Z_FUELLEN);
    PRUEF(SIM_BIS(or_zustand == RR_Z_AUFHEIZEN, 120));
    const rr_ereignis_t *e = letztes(RR_EV_FUELLEN);
    printf("  Erstfüllung %.1f s, Pegel %.2f l\n", e ? e->a / 1000.0 : -1, S.m.pegel);
    PRUEF(e && S.m.pegel >= 1.0 && S.m.pegel < 1.1);
    uint32_t t0 = S.jetzt;
    sim(20);
    PRUEF_GL(or_marke_ist, OR_M_OFFEN1);      // erst nach dem Aufheizen wieder „voll“
    // Beide Kessel kalt: abwechselnd je 3 s (an der Maschine beobachtet), nie beide zugleich
    PRUEF(or_stell[0] == 50 && or_stell[1] == 50 && (S.st.flags & RR_FL_STROMGRENZE));
    PRUEF(wechselt_alle_3s());
    PRUEF(SIM_BIS(or_t[1] >= OR_W(SOLL_DAMPF) - 1000 || or_t[0] >= OR_W(SOLL_KAFFEE) - 100, 1500));
    PRUEF_GL(or_stell[0] + or_stell[1] >= 98, 1);   // der Anschluss bleibt beim Aufheizen ausgelastet
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 1500));
    printf("  bereit nach %.0f s\n", (S.jetzt - t0) / 1000.0);
    sim(2);
    PRUEF_GL(or_marke_ist, OR_M_VOLL);
    sim(600);
    uint32_t w0 = S.m.ssr_wechsel[0], w1 = S.m.ssr_wechsel[1];
    double kmin = 1e9, kmax = -1e9, dmin = 1e9, dmax = -1e9;
    for (int i = 0; i < 6000; i++) {
        sim_schritt();
        kmin = fmin(kmin, tk());
        kmax = fmax(kmax, tk());
        dmin = fmin(dmin, td());
        dmax = fmax(dmax, td());
    }
    printf("  Kaffee %.2f…%.2f °C, Dampf %.2f…%.2f °C, Überschwingen K %.2f D %.2f, SSR-Wechsel je min %u/%u\n", kmin, kmax, dmin,
           dmax, S.m.tmax[0] - 93, S.m.tmax[1] - 122, S.m.ssr_wechsel[0] - w0, S.m.ssr_wechsel[1] - w1);
    PRUEF(S.m.ssr_wechsel[0] - w0 <= 120 && S.m.ssr_wechsel[1] - w1 <= 120);
    PRUEF(kmin > 92.0 && kmax < 93.5 && dmin > 121.0 && dmax < 123.0);   // wie rk_test.c, Kaffee 0,5 K tiefer: Kontrollpause (K3)
    PRUEF(S.m.tmax[0] < 95.0 && S.m.tmax[1] < 125.0);
    PRUEF(!S.m.beide_ssr_gesehen && S.m.imax < 8.6);
    PRUEF_GL(or_verriegelt, 0);
    // Bezug 30 s
    S.m.hebel = true;
    sim(0.05);
    PRUEF(or_zustand == RR_Z_BEZUG && (S.aus & OR_A_PUMPE) && (S.aus & OR_A_EV_R) && !(S.aus & OR_A_EV_C));
    double tmin = 1e9;
    for (int i = 0; i < 2995; i++) {
        sim_schritt();
        tmin = fmin(tmin, tk());
        if (i == 1500) PRUEF(abs(S.st.bezug_ds - 150) <= 2);
    }
    S.m.hebel = false;
    sim(0.1);
    e = letztes(RR_EV_BEZUG_ENDE);
    printf("  Bezug 30 s: Kaffee min %.2f °C, gezählt %.1f s\n", tmin, e ? e->a / 10.0 : -1);
    PRUEF(tmin > 89.9);
    PRUEF(e && abs(e->a - 300) <= 1 && !(S.aus & OR_A_PUMPE));
    PRUEF_GL(ereignisse(RR_EV_BEZUG_START), 1);
    // BEZUG_STOP (Zielgewicht der Waage am ESP): Pumpe aus, bis der Hebel unten war
    S.m.hebel = true;
    sim(10);
    PRUEF_GL(befehl(RR_B_BEZUG_STOP, 0), RR_OK);
    sim(5);
    PRUEF(!(S.aus & OR_A_PUMPE) && or_zustand != RR_Z_BEZUG && abs(or_bezug_ds - 100) <= 2);   // Hebel ist noch oben
    PRUEF(letztes(RR_EV_BEZUG_ENDE) && abs(letztes(RR_EV_BEZUG_ENDE)->a - 100) <= 2);
    S.m.hebel = false;
    sim(0.2);
    PRUEF_GL(befehl(RR_B_BEZUG_STOP, 0), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(or_verriegelt, 0);
    SAUBER();
}

static void test_betrieb(void)
{
    printf("Nachfüllen, Eco, Standby, Dampf aus, Tankbetrieb\n");
    warm();
    PRUEF(bis_bereit());
    // Nachfüllen: erst nach 2 s trocken, nicht im Bezug
    S.m.pegel = 0.95;
    S.m.hebel = true;
    sim(5);
    PRUEF(!(S.aus & OR_A_EV_C) && (S.aus & OR_A_PUMPE) && !(S.aus & OR_A_SSR_DAMPF));
    S.m.hebel = false;
    PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 5));
    PRUEF(SIM_BIS(!or_fuellt, 20));
    sim(0.1);
    PRUEF(letztes(RR_EV_FUELLEN));
    printf("  Nachfüllung %.1f s\n", letztes(RR_EV_FUELLEN) ? letztes(RR_EV_FUELLEN)->a / 1000.0 : -1);
    PRUEF(S.m.pegel >= 1.0 && S.m.pegel < 1.15 && !or_verriegelt);
    // Kurzes Schwappen der Sonde (unter 2 s) füllt nicht
    uint32_t evc = S.evc_ms;
    for (int i = 0; i < 5; i++) {
        S.sonde_zwang = RR_S_TROCKEN;
        sim(1.5);
        S.sonde_zwang = -1;
        sim(3);
    }
    PRUEF_GL(S.evc_ms, evc);
    // Kräftiger Heißwasserbezug: 4 Nachfüllungen in 10 min bleiben unter dem Summenkonto
    for (int i = 0; i < 8; i++) {
        S.m.pegel = 0.95;
        sim(150);
    }
    PRUEF(!or_verriegelt && ereignisse(RR_EV_FUELLEN) == 9);
    // Eco: Soll abgesenkt, Dampf aus, Hebel weckt
    PRUEF_GL(befehl(RR_B_ECO, 1), RR_OK);
    sim(5);
    PRUEF(S.st.soll_kaffee == 7300 && S.st.soll_dampf == 0 && or_stell[1] == 0);
    S.m.hebel = true;
    sim(1);
    PRUEF_GL(or_zustand, RR_Z_BEZUG);
    S.m.hebel = false;
    sim(1);
    PRUEF(or_zustand == RR_Z_AUFHEIZEN || or_zustand == RR_Z_BEREIT);
    // Standby nach Zeit, ECO dazu in test_eco()
    PRUEF_GL(einst(RR_E_AUTO_STANDBY_MIN, 10), RR_OK);
    sim(595);
    PRUEF(or_zustand == RR_Z_BEREIT);
    sim(10);
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    PRUEF(S.aus == 0);
    // Standby: Hebel tut nichts, sicherheitsrelevante Werte nur hier änderbar
    S.m.hebel = true;
    sim(1);
    PRUEF(S.aus == 0 && !or_bezug);
    PRUEF_GL(einst(RR_E_TMAX_DAMPF, 13000), RR_OK);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    sim(1);
    PRUEF(!(S.aus & OR_A_PUMPE) && (S.st.fehler_aktiv & (1u << RR_F_PUMPE_PAUSE)));   // Hebel war schon oben
    S.m.hebel = false;
    sim(0.2);
    PRUEF(!(S.st.fehler_aktiv & (1u << RR_F_PUMPE_PAUSE)));
    PRUEF_GL(einst(RR_E_TMAX_DAMPF, 12900), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9400), RR_OK);
    PRUEF_GL(befehl(RR_B_NEUSTART, 0), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_WERKSEINSTELLUNG, RR_WERK_MAGIE), RR_FALSCHER_ZUSTAND);
    // Dampfkessel aus: heizt und füllt nicht, Kaffee läuft weiter
    PRUEF_GL(einst(RR_E_DAMPF_AN, 0), RR_OK);
    S.m.pegel = 0.5;
    evc = S.evc_ms;
    sim(60);
    PRUEF(or_stell[1] == 0 && S.evc_ms == evc && S.st.soll_dampf == 0 && or_betrieb() && !or_verriegelt);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF_GL(befehl(RR_B_WERKSEINSTELLUNG, 1), RR_ABGELEHNT);
    PRUEF_GL(befehl(RR_B_WERKSEINSTELLUNG, RR_WERK_MAGIE), RR_OK);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_KEINE_KENNLINIE);   // die Einrichtung ist wieder offen
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF_GL(befehl(RR_B_NEUSTART, 0), RR_OK);
    PRUEF(SIM_BIS(or_neustart_noetig() == 1, 4));
    SAUBER();
    // Standby in der ersten Sekunde nach dem Einschalten: gilt, die Maschine heizt nicht los
    warm();
    sim_start(1);
    sim(0.3);
    PRUEF_GL(or_zustand, RR_Z_START);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    sim(5);
    PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0);
    // Tank leer und Dampfkessel trocken: FUELLEN käme nie zum Ende, Auto-Standby gilt trotzdem
    warm();
    ee_einst(RR_E_WASSERQUELLE, 1);
    ee_einst(RR_E_AUTO_STANDBY_MIN, 5);
    S.m.pegel = 0.5;
    S.tank = RR_S_TROCKEN;
    sim_start(1);
    sim(200);
    PRUEF_GL(or_zustand, RR_Z_FUELLEN);
    PRUEF(SIM_BIS(or_zustand == RR_Z_STANDBY, 110));
    SAUBER();
    // Tankbetrieb: Tankventil statt Festwasser
    warm();
    ee_einst(RR_E_WASSERQUELLE, 1);
    PRUEF(bis_bereit());
    S.m.hebel = true;
    sim(1);
    PRUEF((S.aus & OR_A_PUMPE) && (S.aus & OR_A_EV_TAN) && !(S.aus & OR_A_EV_R) && S.st.sonde_tank == RR_S_NASS);
    SAUBER();
}

static void test_verbindung(void)
{
    printf("Verbindungsabriss, 15-Minuten-Regel, stummer ESP\n");
    warm();
    PRUEF(bis_bereit());
    PRUEF(S.st.flags & RR_FL_VERBINDUNG);
    long n = S.st_n;
    S.s3 = false;
    sim(1.3);
    PRUEF(!(S.st.flags & RR_FL_VERBINDUNG) && or_zustand == RR_Z_BEREIT);
    sim(14 * 60);
    PRUEF(or_zustand == RR_Z_BEREIT && fabs(tk() - 93) < 1.0 && fabs(td() - 122) < 1.5);
    PRUEF(S.st_n - n > 8400);   // STATUS läuft weiter
    // Bezug hält die Regel auf, danach greift sie
    S.m.hebel = true;
    sim(75);
    PRUEF_GL(or_zustand, RR_Z_BEZUG);
    S.m.hebel = false;
    sim(1);
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    S.s3 = true;
    sim(1);
    PRUEF(or_zustand == RR_Z_STANDBY && (S.st.flags & RR_FL_VERBINDUNG));   // Verbindung allein schaltet nichts ein
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    SAUBER();
    // ESP nie zu hören (keine Sendefreigabe): Die Maschine bleibt benutzbar, nur Auto-Standby gilt
    warm();
    S.s3 = false;
    PRUEF(bis_bereit());
    PRUEF(!SIM_BIS(or_zustand == RR_Z_STANDBY, 118 * 60));
    PRUEF(SIM_BIS(or_zustand == RR_Z_STANDBY, 150));
    SAUBER();
}

static void test_neustart(void)
{
    printf("Neustart im Füllen und im Bezug, Stromausfall\n");
    // Bezug: nach dem Netzausfall steht der Hebel noch oben, die Pumpe bleibt aus, bis er unten war
    warm();
    PRUEF(bis_bereit());
    S.m.hebel = true;
    sim(10);
    PRUEF(S.aus & OR_A_PUMPE);
    sim_start(1);
    uint32_t p = S.pumpe_ms;
    sim(20);
    PRUEF(S.pumpe_ms == p && or_betrieb() && (S.st.fehler_aktiv & (1u << RR_F_PUMPE_PAUSE)));
    S.m.hebel = false;
    sim(1);
    S.m.hebel = true;
    sim(1);
    PRUEF(S.aus & OR_A_PUMPE);
    SAUBER();
    // Nachfüllen: ein Netzausfall mitten im Füllen ist kein Fehler, die zweite Füllung wird fertig
    warm();
    PRUEF(bis_bereit());
    S.m.pegel = 0.9;
    PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 6));
    sim(1.5);
    PRUEF_GL(or_marke_ist, OR_M_OFFEN1);
    sim_start(1);
    PRUEF(SIM_BIS(or_sonde[0] == RR_S_NASS && !or_fuellt, 15));
    PRUEF(!or_verriegelt && S.m.pegel >= 1.0 && S.m.pegel < 1.15);
    PRUEF(SIM_BIS(or_marke_ist == OR_M_VOLL, 900) && !or_verriegelt);
    SAUBER();
    // Erstfüllung unterbrochen: danach gilt die kurze Füllzeit. F12, kalt quittieren, dann wieder die lange.
    kalt(0.1);
    sim_start(1);
    PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 5));
    sim(10);
    sim_start(1);
    PRUEF(SIM_BIS(verriegelt(RR_F_FUELLZEIT), 20));
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_FEHLER_AKTIV);
    PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT), RR_URSACHE_BESTEHT);   // im selben Lauf noch nicht
    sim(0.2);
    PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT), RR_OK);
    sim(0.2);
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(SIM_BIS(or_zustand == RR_Z_AUFHEIZEN, 60));
    PRUEF(S.m.pegel >= 1.0 && S.m.pegel < 1.1);
    SAUBER();
    // Neustart durch Pin oder Software: Standby, kein Fehler, startet nicht von selbst
    for (int u = 2; u <= 4; u += 2) {
        warm();
        sim_start((uint8_t)u);
        sim(3);
        PRUEF(or_zustand == RR_Z_STANDBY && !or_verriegelt);
    }
}

// ------------------------------------------------------------------ Einstellungen im EEPROM
// Einrichtung offen (kennlinie_belegt = 0): kein Heizen, kein Füllen, kein Bezug, egal was ESP, Display, Hebel und Sonden tun
static void test_einrichtung(void)
{
    printf("Einrichtung offen: weder Netz-Ein noch Befehle, Tasten, Hebel oder Sonden schalten eine Last\n");
    long an = 0, falsch = 0;
    for (int l = 0; l < 60; l++) {
        sim_neu(20 + l, 20 + l, l & 1 ? 0.2 : 1.4);
        if (l % 3 == 1) ee_einst(RR_E_WASSERQUELLE, 1);
        if (l % 3 == 2) for (int i = 0; i < 256; i++) S.ee[i] = (uint8_t)(i * 7 + l);   // Rockets Werte: F22, dann Werkswerte
        sim_start((uint8_t)(l % 4 ? 1 : 1 + l % 5));
        PRUEF_GL(OR_W(KENNLINIE_BELEGT), 0);
        for (int i = 0; i < 3000; i++) {
            uint8_t nutz[8];
            if (i % 37 == 0) s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(RR_B_QUITTIEREN, 0, nutz));
            if (i % 41 == 0) s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(RR_B_EIN, 0, nutz));
            if (i % 53 == 0) s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(RR_B_ECO, i & 1, nutz));
            if (i % 211 == 0) s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(RR_B_WERKSEINSTELLUNG, RR_WERK_MAGIE, nutz));
            if (i % 300 == 0) S.m.hebel = !S.m.hebel;
            if (i % 400 == 0) S.sonde_zwang = rand() % 3 - 1;
            if (i % 500 == 0) S.tank = rand() % 3;
            sim_schritt();
            an += (S.aus & OR_A_LASTEN) != 0;
            falsch += or_betrieb();
        }
        PRUEF(or_aktiv & OR_BIT32(RR_F_KEINE_KENNLINIE));
    }
    PRUEF_GL(an, 0);
    PRUEF_GL(falsch, 0);
    // Freigeben nur durch EINST_SCHREIBEN und nur im Standby. Danach startet erst ein EIN
    sim_neu(20, 20, 0.3);
    sim_start(1);
    sim(2);
    or_fehler(RR_F_EINSTELLUNGEN, 0);
    PRUEF_GL(einst(RR_E_KENNLINIE_BELEGT, 1), RR_FALSCHER_ZUSTAND);
    sim(0.2);
    PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_OK);
    sim(0.2);
    PRUEF_GL(einst(RR_E_KENNLINIE_BELEGT, 1), RR_OK);
    sim(5);
    PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 5));
    SAUBER();
}

static void test_eeprom(void)
{
    printf("EEPROM: zwei Kopien, Stromausfall an jeder Stelle, selten schreiben\n");
    warm();
    sim_start(4);
    sim(10);
    long n = S.ee_schreib;
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9500), RR_OK);
    sim(4.5);
    PRUEF_GL(S.ee_schreib, n);   // frühestens 5 s nach der Änderung
    sim(3);
    PRUEF_GL(S.ee_schreib, n + EE_WORTE);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9500), RR_OK);
    sim(120);
    PRUEF_GL(S.ee_schreib, n + EE_WORTE);   // gleicher Wert schreibt nicht
    for (int i = 0; i < 600; i++) {   // zehn Minuten lang jede Sekunde ändern: höchstens ein Speichern je Minute
        (void)einst(RR_E_SOLL_KAFFEE, 9000 + i % 7);
        sim(0.99);
    }
    printf("  600 Änderungen in 10 min: %ld Mal gespeichert\n", (S.ee_schreib - n - EE_WORTE) / EE_WORTE);
    PRUEF(S.ee_schreib - n - EE_WORTE <= 11 * EE_WORTE);
    // Neustart lädt den letzten Stand
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9111), RR_OK);
    sim(70);
    sim_start(4);
    sim(2);
    PRUEF(OR_W(SOLL_KAFFEE) == 9111 && OR_W(KENNLINIE_BELEGT) == 1 && !or_verriegelt);
    // Strom fällt nach dem k-ten Wort aus, ganz oder halb geschrieben: danach gilt der alte oder der neue Stand
    int alt = 0, neu = 0;
    for (int halb = 0; halb < 2; halb++)
        for (int k = 0; k <= EE_WORTE + 1; k++) {
            warm();
            ee_einst(RR_E_SOLL_KAFFEE, 9200);
            sim_start(4);
            sim(2);
            PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9600), RR_OK);
            S.ee_schreib = 0;
            S.ee_strom_weg = k;
            S.ee_halb = halb;
            sim(7.5);
            S.ee_strom_weg = -1;
            sim_start(4);
            PRUEF(!or_verriegelt);
            if (OR_W(SOLL_KAFFEE) == 9200) alt++;
            else if (OR_W(SOLL_KAFFEE) == 9600) neu++;
            else PRUEF(!"weder alter noch neuer Stand");
            PRUEF_GL(OR_W(KENNLINIE_BELEGT), 1);
        }
    printf("  %d Stromausfälle beim Speichern: %d Mal alter, %d Mal neuer Stand\n", 2 * (EE_WORTE + 2), alt, neu);
    PRUEF(alt >= 70 && neu >= 2);
    // Füllmarke halb geschrieben: nie „leer“, also nie wieder die lange Füllzeit
    for (int k = 0; k < 70; k++) {
        warm();
        sim_start(1);
        sim(2);
        for (int i = 0; i < k; i++) {   // den Ring bis zum Platz k füllen
            or_marke_soll = (uint8_t)(or_marke_soll == OR_M_VOLL ? OR_M_OFFEN1 : OR_M_VOLL);
            if (or_eeprom_auftrag()) {
                S.ee[or_ee_adr] = or_ee_daten[0];
                S.ee[or_ee_adr + 1] = or_ee_daten[1];
                or_eeprom_fertig(1);
            }
            or_aus = 0;
        }
        uint8_t vor = or_marke_ist;
        or_einst_init();
        PRUEF_GL(or_marke_ist, vor);
        or_marke_soll = OR_M_OFFEN2;
        or_aus = 0;
        PRUEF(or_eeprom_auftrag());
        S.ee[or_ee_adr] = or_ee_daten[0];
        S.ee[or_ee_adr + 1] = 0xFF;
        or_einst_init();
        PRUEF(or_marke_ist == vor);
    }
}

// ------------------------------------------------------------------ Wächter: jeder mit eingespeistem Fehler, dazu Gegenprobe
// Jede Funktion liefert true, wenn der Wächter mit genau seiner Fehlernummer in der erwarteten Zeit reagiert und danach alles
// aus ist. Mit abgeschaltetem Wächter muss sie false liefern.
static bool alles_aus(int nr) { return verriegelt(nr) && or_zustand == RR_Z_FEHLER && S.aus == 0; }

static bool fuehler(int i, bool offen)
{
    warm();
    if (!bis_bereit()) return false;
    if (offen) S.m.ntc_offen[i] = true;
    else S.m.ntc_kurz[i] = true;
    sim(0.45);
    if (or_verriegelt) return false;          // nicht vor 0,5 s
    sim(0.3);
    if (!alles_aus(RR_F_NTC_KAFFEE + i)) return false;
    if (befehl(RR_B_QUITTIEREN, RR_F_NTC_KAFFEE + i) != RR_URSACHE_BESTEHT) return false;
    S.m.ntc_offen[i] = S.m.ntc_kurz[i] = false;
    sim(1);
    return befehl(RR_B_QUITTIEREN, RR_F_NTC_KAFFEE + i) == RR_OK;
}
static bool w_ntc_k(void) { return fuehler(0, true) && fuehler(0, false); }
static bool w_ntc_d(void) { return fuehler(1, true) && fuehler(1, false); }

static bool ueber(int i, double t, double zurueck)
{
    warm();
    if (!bis_bereit()) return false;
    S.m.tw[i] = S.m.ts[i] = t;
    sim(3);
    if (!alles_aus(RR_F_UEBERTEMP_KAFFEE + i)) return false;
    S.m.tw[i] = S.m.ts[i] = t - 4.5;          // noch keine 5 K unter der Grenze
    sim(3);
    if (befehl(RR_B_QUITTIEREN, 0) != RR_URSACHE_BESTEHT) return false;
    S.m.tw[i] = S.m.ts[i] = zurueck;
    sim(3);
    return befehl(RR_B_QUITTIEREN, 0) == RR_OK;
}
static bool w_ueber_k(void) { return ueber(0, 113, 100); }
static bool w_ueber_d(void) { return ueber(1, 133, 120); }

static bool w_wirkung_k(void)
{
    // Beide Kessel kalt: Seit der Probe auf vertauschte Fühler (K4) heizt zuerst nur der Kaffeekessel mit voller Leistung. Bleibt er
    // kalt, setzt sie zweimal aus, und der Fehler kommt nach rund 120 statt 240 s
    kalt(1.4);
    S.m.heizung_defekt[0] = true;
    sim_start(1);
    sim(100);
    if (or_verriegelt || !SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE), 40)) return false;
    kalt(1.4);                                // Kaffee allein: volle Leistung
    ee_einst(RR_E_DAMPF_AN, 0);
    S.m.heizung_defekt[0] = true;
    sim_start(1);
    sim(100);
    if (or_verriegelt) return false;
    return SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE), 40);
}
static bool w_wirkung_d(void)
{
    sim_neu(93, 60, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.m.heizung_defekt[1] = true;
    sim_start(1);
    if (!SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_DAMPF), 230) || S.jetzt < 100000) return false;
    kalt(1.4);                                // beide Kessel kalt: halbe Leistung, nach der Probe am Kaffeekessel (K4)
    S.m.heizung_defekt[1] = true;
    sim_start(1);
    if (!SIM_BIS(or_stell[1], 30)) return false;
    sim(100);
    return !or_verriegelt && SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_DAMPF), 200);
}
static bool trocken_k(void)
{
    kalt(1.4);
    S.m.rate100[0] *= 4;
    S.m.tau_heiz = 2;
    sim_start(1);
    if (!SIM_BIS(alles_aus(RR_F_TROCKEN_KAFFEE), 40) || S.m.tmax[0] >= 60) return false;
    kalt(1.4);                                // Kaffee allein, volle Leistung
    ee_einst(RR_E_DAMPF_AN, 0);
    S.m.rate100[0] *= 4;
    S.m.tau_heiz = 2;
    sim_start(1);
    return SIM_BIS(alles_aus(RR_F_TROCKEN_KAFFEE), 40) && S.m.tmax[0] < 60;
}
static bool trocken_d(void)
{
    sim_neu(93, 60, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.m.rate100[1] *= 4;
    S.m.tau_heiz = 2;
    sim_start(1);
    if (!SIM_BIS(alles_aus(RR_F_TROCKEN_DAMPF), 60) || S.m.tmax[1] >= 100) return false;
    kalt(1.4);                                // beide Kessel kalt: im Wechsel mit dem Kaffeekessel
    S.m.rate100[1] *= 4;
    S.m.tau_heiz = 2;
    sim_start(1);
    return SIM_BIS(alles_aus(RR_F_TROCKEN_DAMPF), 75) && S.m.tmax[1] < 60;   // erst nach der Probe am Kaffeekessel (K4)
}
// Gemessen an der Maschine: Der volle Kaffeekessel steigt allein mit 0,55 K/s, das ist im Modell Leistung 1,5. Weniger gibt es nicht
static bool mit_echter_leistung(bool (*f)(void))
{
    const double merk = sim_leistung;
    sim_leistung = fmax(merk, 1.5);
    const bool gut = f();
    sim_leistung = merk;
    return gut;
}
static bool w_trocken_k(void) { return mit_echter_leistung(trocken_k); }
static bool w_trocken_d(void) { return mit_echter_leistung(trocken_d); }
// an der Maschine: 10 s Kaffeeheizung in der Einrichtung, der Kessel war voll, trotzdem F08. Danach auch das Aufheizen
static void test_nah_an_der_heizung(void)
{
    const double merk = sim_leistung;
    printf("Fühler nahe an der Heizung, volle Kessel: kein F08 und F09\n");
    sim_leistung = 1.5;                       // 0,55 K/s allein
    for (int h = 0; h < 2; h++) {
        sim_neu(23.86, 28.15, 1.4);
        sim_nah(.7);
        sim_start(1);
        sim(4);
        (void)befehl(RR_B_SERVICE, 1);
        for (int i = 0; i < 9; i++) {
            PRUEF_GL(befehl(RR_B_AUSGANG, ((RR_A_SSR_KAFFEE + h) << 8) | 1), RR_OK);
            sim(1);
        }
        int16_t vor = or_t[h];
        for (int i = 0; i < 660; i++) {
            sim(.1);                          // auch nicht als „aktiv“ gemeldet: Daran bricht der ESP die Zuordnung ab
            PRUEF(!((S.st.fehler_aktiv | S.st.fehler_verriegelt) & (1u << RR_F_TROCKEN_KAFFEE | 1u << RR_F_TROCKEN_DAMPF)));
            if (i == 59 && !h) PRUEF(or_t[0] - vor > 500);   // so steil war es wirklich
        }
        PRUEF(!or_verriegelt);
    }
    for (int g = 0; g < 2; g++)
        for (int d = 0; d < 2; d++)
            for (int k = 0; k < 3; k++) {
                sim_neu(k ? (k == 1 ? 60 : 92) : 20, k ? (k == 1 ? 90 : 60) : 28, 1.4);
                ee_einst(RR_E_KENNLINIE_BELEGT, 1);
                if (d) ee_einst(RR_E_DAMPF_AN, 0);
                sim_nah(g ? 1 : .7);
                PRUEF(bis_bereit());
                sim(600);
                PRUEF(!or_verriegelt);
            }
    sim_leistung = merk;
}
static bool klebt(int i)
{
    kalt(1.4);
    sim_start(4);                             // Standby
    sim(2);
    S.m.ssr_klebt[i] = true;
    return SIM_BIS(alles_aus(RR_F_SSR_KLEBT_KAFFEE + i), 90) && S.m.tmax[i] < 50;
}
static bool w_klebt_k(void) { return klebt(0); }
static bool w_klebt_d(void) { return klebt(1); }

// Der bekannte Fehler der Originalmaschine: beim Aufheizen meldet die Sonde ab 100…105 °C „trocken“, obwohl der Kessel voll ist
static bool heiss_trocken(void)
{
    sim_neu(93, 102, 1.05);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.m.pegel = 1.4;
    sim_start(1);
    sim(5);
    if (or_marke_ist != OR_M_VOLL) return false;
    S.sonde_zwang = RR_S_TROCKEN;
    return true;
}
static bool w_fuellzeit(void)
{
    if (!heiss_trocken()) return false;
    uint32_t e0 = S.evc_ms;
    if (!SIM_BIS(alles_aus(RR_F_FUELLZEIT), 14)) return false;
    if (S.evc_ms - e0 > 10200 || S.m.pegel >= S.m.pegel_voll) return false;
    // heiß und weiter trocken: Quittieren abgelehnt, auch Aus und Ein gibt keine neue Füllzeit
    for (int i = 0; i < 30; i++)              // auch nicht in den ersten Takten nach dem Fehler
        if (befehl(RR_B_QUITTIEREN, i & 1 ? 0 : RR_F_FUELLZEIT) != RR_URSACHE_BESTEHT) return false;
    for (int i = 0; i < 6; i++) {
        sim_start(1);
        sim(12);
        if (!alles_aus(RR_F_FUELLZEIT)) return false;
    }
    // Umweg über „Dampf aus“: Kaffee geht wieder, die Füllsperre bleibt
    if (einst(RR_E_DAMPF_AN, 0) != RR_OK) return false;
    sim(0.2);
    if (befehl(RR_B_QUITTIEREN, 0) != RR_OK || befehl(RR_B_EIN, 0) != RR_OK) return false;
    sim(5);
    if (einst(RR_E_DAMPF_AN, 1) != RR_OK) return false;
    sim(12);
    if (!alles_aus(RR_F_FUELLZEIT) || S.m.pegel >= S.m.pegel_voll) return false;
    // Sonde meldet wieder nass: quittieren geht
    S.sonde_zwang = -1;
    sim(1);
    return befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT) == RR_OK && S.evc_ms - e0 <= 10200;
}
// Kurze Füllzeit: ohne sie gälte überall die lange aus der Einstellung (120 s), der Kessel liefe über
static bool w_kurz(void)
{
    if (!heiss_trocken()) return false;
    sim(130);
    return alles_aus(RR_F_FUELLZEIT) && S.m.pegel < S.m.pegel_voll;
}
static bool w_konto(void)                     // Sonde flattert beim Aufheizen: jede Füllung für sich ist kurz
{
    if (!heiss_trocken()) return false;
    S.sonde_zwang = -1;
    S.flatter_s = 7.5;
    if (!SIM_BIS(alles_aus(RR_F_FUELLZEIT), 300)) return false;
    for (int i = 0; i < 4; i++) {             // und nach F12 immer wieder Aus und Ein
        sim_start(1);
        sim(60);
    }
    return S.m.pegel < S.m.pegel_voll;
}
static bool w_marke(void)                     // Aus und Ein mitten im Füllen, kurz und bis knapp vor die Höchstzeit
{
    static const double pause[] = {5, 9.5, 9.9};
    for (int k = 0; k < 3; k++) {
        if (!heiss_trocken()) return false;
        for (int i = 0; i < 12; i++) {
            if (SIM_BIS(S.aus & OR_A_EV_C, 6)) sim(pause[k]);
            sim_start(1);
        }
        sim(6);
        if (!alles_aus(RR_F_FUELLZEIT) || S.m.pegel >= S.m.pegel_voll) return false;
    }
    return true;
}
static bool w_frage(void)                     // F12 übersteht Netz-Aus, auch wenn die Sonde danach nass meldet
{
    kalt(0.1);
    S.sonde_zwang = RR_S_TROCKEN;
    sim_start(1);
    if (!SIM_BIS(alles_aus(RR_F_FUELLZEIT), 45)) return false;
    sim(0.5);
    S.sonde_zwang = RR_S_NASS;
    uint32_t e0 = S.evc_ms;
    for (int i = 0; i < 3; i++) {
        sim_start(1);
        for (int k = 0; k < 1000; k++) {
            sim_schritt();
            if (S.aus & OR_A_LASTEN) return false;
        }
    }
    return alles_aus(RR_F_FUELLZEIT) && S.evc_ms == e0;
}
static bool w_f12_fuehler(void)               // Dampffühler defekt: ein heißer Kessel darf nicht als kalt gelten
{
    if (!heiss_trocken() || !SIM_BIS(alles_aus(RR_F_FUELLZEIT), 14)) return false;
    S.m.ntc_offen[1] = true;
    sim(1);
    if (befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT) != RR_URSACHE_BESTEHT) return false;
    S.m.ntc_offen[1] = false;                 // und eine Sonde ohne Messung ist kein leerer Kessel
    S.sonde_zwang = RR_S_UNBEKANNT;
    sim(3);
    return befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT) == RR_URSACHE_BESTEHT && or_marke_soll != OR_M_LEER;
}
// Einstellung und Quittieren im selben Takt, wie sie der ESP hintereinander sendet. Liefert das Ergebnis des Quittierens.
static int einst_und_quittieren(uint16_t s, int32_t wert, int nr)
{
    uint8_t nutz[16];
    int n = S.ant_n;
    s3_senden(RR_EINST_SCHREIBEN, nutz, rr_pack_einst_schreiben(s, wert, nutz));
    s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(RR_B_QUITTIEREN, nr, nutz));
    for (int i = 0; i < 5 && S.ant_n == n; i++) sim_schritt();
    return S.ant_n == n ? -1 : S.ant.ergebnis;
}
static bool w_live(void)                      // Quittieren darf nicht mit der Ursache von vorhin rechnen
{
    // F12: Dampfkessel aus, Ursache ruht. „Dampf an“ und Quittieren zusammen: heiß und trocken, also abgelehnt
    if (!heiss_trocken() || !SIM_BIS(alles_aus(RR_F_FUELLZEIT), 14)) return false;
    if (einst(RR_E_DAMPF_AN, 0) != RR_OK) return false;
    sim(0.3);
    if (einst_und_quittieren(RR_E_DAMPF_AN, 1, RR_F_FUELLZEIT) != RR_URSACHE_BESTEHT || or_marke_soll == OR_M_LEER) return false;
    // F13: dasselbe mit einer Sonde ohne Messung
    warm();
    if (!bis_bereit()) return false;
    S.sonde_zwang = RR_S_UNBEKANNT;
    if (!SIM_BIS(alles_aus(RR_F_SONDE), 15) || einst(RR_E_DAMPF_AN, 0) != RR_OK) return false;
    sim(0.3);
    if (einst_und_quittieren(RR_E_DAMPF_AN, 1, RR_F_SONDE) != RR_URSACHE_BESTEHT) return false;
    // F05: Grenze gesenkt und quittiert, der Kessel liegt schon über der neuen
    warm();
    if (!bis_bereit()) return false;
    S.m.tw[1] = S.m.ts[1] = 133;
    sim(3);
    if (!alles_aus(RR_F_UEBERTEMP_DAMPF)) return false;
    S.m.tw[1] = S.m.ts[1] = 120;
    sim(3);
    return einst_und_quittieren(RR_E_TMAX_DAMPF, 11800, RR_F_UEBERTEMP_DAMPF) == RR_URSACHE_BESTEHT;
}
static bool w_stop(void)                      // BEZUG_STOP, der Hebel bleibt oben
{
    warm();
    if (!bis_bereit()) return false;
    S.m.hebel = true;
    sim(10);
    if (!(S.aus & OR_A_PUMPE) || befehl(RR_B_BEZUG_STOP, 0) != RR_OK) return false;
    uint32_t p = S.pumpe_ms;
    S.s3 = false;                             // ESP verstummt: nach 15 min Standby
    sim(20);
    if (S.st.fehler_aktiv) return false;      // ein gewolltes Ende ist kein hängender Hebel
    if (SIM_BIS(or_zustand == RR_Z_STANDBY, 14.5 * 60)) return false;
    if (!SIM_BIS(or_zustand == RR_Z_STANDBY, 60) || S.pumpe_ms != p) return false;
    warm();                                   // dasselbe mit ESP: Auto-Standby zählt ab dem Stop
    ee_einst(RR_E_AUTO_STANDBY_MIN, 5);
    if (!bis_bereit()) return false;
    S.m.hebel = true;
    sim(10);
    if (befehl(RR_B_BEZUG_STOP, 0) != RR_OK) return false;
    return SIM_BIS(or_zustand == RR_Z_STANDBY, 310);
}
static bool w_doppel(void)                    // die Folge läuft nach 256 Rahmen über
{
    uint8_t nutz[16];
    warm();
    if (!bis_bereit() || befehl(RR_B_EIN, 0) != RR_OK) return false;
    uint8_t f = S.befehl_folge;
    while ((uint8_t)(S.folge + 1) != f) {     // HERZ, bis dieselbe Folge wieder dran ist
        s3_senden(RR_HERZ, nutz, 0);
        if (S.folge % 4 == 0 && (uint8_t)(S.folge + 1) != f) sim_schritt();
    }
    if (befehl(RR_B_STANDBY, 0) != RR_OK || S.befehl_folge != f || or_zustand != RR_Z_STANDBY) return false;
    // Gleicher Befehl, gleiche Folge, aber mehr als eine Sekunde später: Auch der zweite Bezug muss enden
    warm();
    if (!bis_bereit()) return false;
    for (int i = 0; i < 2; i++) {
        S.m.hebel = true;
        sim(2);
        if (!(S.aus & OR_A_PUMPE)) return false;
        if (i) S.folge = (uint8_t)(f - 1);
        if (befehl(RR_B_BEZUG_STOP, 0) != RR_OK) return false;
        f = S.befehl_folge;
        sim(0.1);
        if (S.aus & OR_A_PUMPE) return false;
        S.m.hebel = false;
        sim(0.2);
    }
    // Innerhalb des Fensters bleibt es bei einer Ausführung: die Wiederholung bekommt das alte Ergebnis
    if (befehl(RR_B_ECO, 1) != RR_OK) return false;
    for (int i = 0; i < RR_WIEDERHOLUNGEN; i++) {
        sim(RR_WIEDERHOLEN_MS / 1000.0);
        S.folge = (uint8_t)(S.befehl_folge - 1);
        if (befehl(RR_B_ECO, 1) != RR_OK) return false;   // neu ausgeführt wäre FALSCHER_ZUSTAND
    }
    return true;
}
static bool w_zeit(void)                      // Zeitgeber steht: nach 0,3 s keine Freigabe und alle Lasten aus
{
    warm();
    if (!bis_bereit()) return false;
    S.m.hebel = true;
    sim(1);
    if (!(S.aus & OR_A_PUMPE)) return false;
    S.zeit_steht = true;
    for (int i = 0; i < 45; i++) sim_schritt();
    return S.aus == 0 && S.wd_fehlt >= 5;
}
static bool w_ausgang(void)                   // Ausgang im RAM verfälscht: keine Freigabe
{
    warm();
    if (!bis_bereit()) return false;
    or_aus ^= OR_A_EV_C;
    sim_schritt();
    return S.wd_fehlt == 1;
}
static bool w_sonde(void)
{
    warm();
    if (!bis_bereit()) return false;
    S.sonde_zwang = RR_S_UNBEKANNT;
    sim(2.5);
    if (or_stell[1] || (S.aus & (OR_A_SSR_DAMPF | OR_A_EV_C)) || or_verriegelt) return false;
    sim(8);
    if (or_verriegelt) return false;          // erst nach 10 s „unbekannt“
    return SIM_BIS(alles_aus(RR_F_SONDE), 3);
}
static bool w_tank(void)                      // Pumpe gesperrt, Kaffee heizt weiter, kein verriegelter Fehler
{
    warm();
    ee_einst(RR_E_WASSERQUELLE, 1);
    if (!bis_bereit()) return false;
    S.m.hebel = true;
    sim(1);
    if (!(S.aus & OR_A_PUMPE)) return false;
    S.tank = RR_S_TROCKEN;
    sim(0.5);
    if (S.aus & (OR_A_PUMPE | OR_A_EV_TAN)) return false;
    if (!(S.st.fehler_aktiv & (1u << RR_F_WASSERMANGEL)) || or_verriegelt) return false;
    S.tank = RR_S_UNBEKANNT;
    sim(4);
    return !(S.aus & OR_A_PUMPE) && or_betrieb();
}
static bool w_leck(void)                      // Lecksensor nass: alles aus und verriegelt, Quittieren erst trocken
{
    warm();
    ee_einst(RR_E_LECK_AN, 1);
    S.tank = RR_S_TROCKEN;
    if (!bis_bereit()) return false;
    S.m.hebel = true;
    sim(1);
    if (!(S.aus & OR_A_PUMPE)) return false;
    S.tank = RR_S_NASS;
    if (!SIM_BIS(alles_aus(RR_F_LECK), 5) || befehl(RR_B_QUITTIEREN, 0) != RR_URSACHE_BESTEHT) return false;
    S.tank = RR_S_TROCKEN;
    sim(1);
    return alles_aus(RR_F_LECK) && befehl(RR_B_QUITTIEREN, 0) == RR_OK;
}
static bool w_neustart(void)                  // Watchdog oder Unterspannung: aus bleiben, bis quittiert ist
{
    for (int u = 3; u <= 5; u += 2) {
        warm();
        sim_start((uint8_t)u);
        sim(5);
        if (!alles_aus(RR_F_NEUSTART) || befehl(RR_B_EIN, 0) != RR_FEHLER_AKTIV) return false;
        if (befehl(RR_B_QUITTIEREN, RR_F_NEUSTART) != RR_OK) return false;
        sim(0.2);
        if (or_zustand != RR_Z_STANDBY) return false;
    }
    return true;
}
static bool w_kennlinie(void)
{
    sim_neu(20, 20, 1.4);                     // Werkseinstellung: Einrichtung offen
    sim_start(1);
    sim(5);
    return (S.st.fehler_aktiv & (1u << RR_F_KEINE_KENNLINIE)) && or_zustand == RR_Z_STANDBY && S.aus == 0 &&
           !(S.st.flags & RR_FL_KENNLINIE) && befehl(RR_B_EIN, 0) == RR_KEINE_KENNLINIE;
}
// Einrichtung offen: Selbst wenn der Zustand verfälscht auf Betrieb steht, geht keine Last an
static bool w_einricht(void)
{
    static const uint8_t z[] = {RR_Z_FUELLEN, RR_Z_AUFHEIZEN, RR_Z_BEREIT, RR_Z_BEZUG, RR_Z_ECO};
    bool an = false;
    for (int i = 0; i < 40; i++) {
        kalt(i & 1 ? 0.3 : 1.4);
        ee_einst(RR_E_KENNLINIE_BELEGT, 0);
        ee_einst(RR_E_WASSERQUELLE, i >> 1 & 1);
        sim_start(1);
        sim(3);
        or_zustand = z[i % 5];
        S.m.hebel = i % 3 == 0;
        for (int k = 0; k < 600; k++) {
            sim_schritt();
            an |= (S.aus & OR_A_LASTEN) != 0;
        }
    }
    return !an;
}
static bool w_einst(void)
{
    // beide Kopien verfälscht
    warm();
    ee_einst(RR_E_SOLL_KAFFEE, 9400);
    ee_einst(RR_E_SOLL_KAFFEE, 9500);
    S.ee[20] ^= 1;
    S.ee[96 + 20] ^= 1;
    sim_start(1);
    sim(2);
    if (!alles_aus(RR_F_EINSTELLUNGEN) || OR_W(KENNLINIE_BELEGT) != 0) return false;
    if (befehl(RR_B_QUITTIEREN, 0) != RR_OK) return false;
    // RAM im Betrieb verfälscht
    warm();
    if (!bis_bereit()) return false;
    or_einst.w[OR_W_SOLL_DAMPF] ^= 0x0400;
    sim(11);
    if (!alles_aus(RR_F_EINSTELLUNGEN)) return false;
    // EEPROM nimmt nichts mehr an, EEPROM antwortet nicht
    for (int i = 0; i < 2; i++) {
        warm();
        sim_start(4);
        sim(1);
        if (i) S.ee_stumm = true;
        else S.ee_defekt = true;
        if (einst(RR_E_SOLL_KAFFEE, 9400) != RR_OK || !SIM_BIS(alles_aus(RR_F_EINSTELLUNGEN), 10)) return false;
        // Solange F22 steht, schreibt der Kern nicht weiter (bis 1.12 alle 2 s, das verschleißt die Zelle)
        const uint32_t folge = or_einst.folge;
        sim(60);
        if (or_einst.folge != folge || !alles_aus(RR_F_EINSTELLUNGEN)) return false;
        // Quittieren versucht es erneut: Der Fehler kommt wieder, solange das EEPROM defekt ist, danach steht der neue Wert
        sim(0.2);
        if (befehl(RR_B_QUITTIEREN, 0) != RR_OK || !SIM_BIS(alles_aus(RR_F_EINSTELLUNGEN), 70)) return false;
        S.ee_defekt = S.ee_stumm = false;
        sim(0.2);
        if (befehl(RR_B_QUITTIEREN, 0) != RR_OK) return false;
        sim(70);
        if (or_verriegelt) return false;
        sim_start(4);
        if (OR_W(SOLL_KAFFEE) != 9400) return false;
    }
    return true;
}
// EEPROM mit fremdem Inhalt (beim ersten Start stehen dort Rockets Werte): Die Füllmarke darf nie „nie gefüllt“ heißen, auch
// nicht nach weiteren Starts oder einem Stromausfall mitten im Neuschreiben des Rings
// abbruch = so viele Zehntelsekunden bis zum ersten Aus, 0 = keines. ruhe = Standby; sonst läuft die Maschine von selbst an, wenn die
// Kennlinie ab Werk belegt ist, und die Marken des Füllens stehen dann hinter dem neu geschriebenen Ring
static bool fremd_start(int abbruch, bool ruhe)
{
    if (abbruch) {
        sim_start(1);
        sim(abbruch * 0.1);
    }
    for (int i = 0; i < 3; i++) {             // Reste dürfen auch später nicht wieder gelten
        sim_start(1);
        if (or_marke_soll == OR_M_LEER) return false;
        if (ruhe) (void)befehl(RR_B_STANDBY, 0);   // mit F22 abgelehnt, dann ist ohnehin alles aus
        sim(8);                               // Ring neu geschrieben, danach sind die Werkswerte gespeichert
        if (or_marke_ist != or_marke_soll || or_marke_ist == OR_M_LEER) return false;
    }
    for (int i = 0; i < 32; i++) {            // kein fremder Platz ist übrig
        uint8_t f = S.ee[192 + 2 * i], m = (uint8_t)(S.ee[193 + 2 * i] ^ (uint8_t)~f);
        if (f < 16 || f >= 16 + 40 || (ruhe && f != 16 + i) || m > 3 || m == OR_M_LEER) return false;
    }
    return !or_ee_fehler;
}
// Das Kaffee-Soll geht bis 100 °C (bei 1.7 bis 1.10 bis 98): Ein höherer Wert im EEPROM wird begrenzt, alles andere bleibt
static void test_soll_begrenzt(void)
{
    printf("EEPROM: Kaffee-Soll über 100 °C\n");
    static const int16_t alt[] = {9800, 9801, 9900, 10000, 10001, 10100, 11000};
    for (int kopien = 1; kopien <= 2; kopien++)
        for (size_t i = 0; i < sizeof alt / sizeof alt[0]; i++) {
            warm();
            ee_einst(RR_E_SOLL_DAMPF, 12100);
            for (int k = 0; k < kopien; k++) ee_einst(RR_E_WASSERQUELLE, k);
            for (int ab = 0; ab <= 96; ab += 96) {             // gültige Prüfsumme, Soll über der neuen Grenze
                or_einst_t e;
                memcpy(&e, S.ee + ab, sizeof e);
                if (e.magie != 0x52) continue;
                e.w[OR_W_SOLL_KAFFEE] = alt[i];
                uint16_t c = 0xFFFF;
                for (size_t n = 0; n < OR_CRC_BYTES; n++) c = or_crc16(c, ((uint8_t *)&e)[n]);
                e.crc = c;
                memcpy(S.ee + ab, &e, sizeof e);
            }
            for (int n = 0; n < 2; n++) {
                sim_start(1);
                sim(25);                                       // länger als die Prüfung im RAM (10 s)
                PRUEF_GL(OR_W(SOLL_KAFFEE), alt[i] > 10000 ? 10000 : alt[i]);
                PRUEF(OR_W(SOLL_DAMPF) == 12100 && OR_W(KENNLINIE_BELEGT) == 1 && OR_W(WASSERQUELLE) == kopien - 1);
                PRUEF(!or_verriegelt && or_ee_stand == 0);
            }
            SAUBER();
        }
}

static bool w_fremd(void)
{
    // „nie gefüllt“ an jedem einzelnen Platz, sonst fremde Bytes; einmal Einstellungen fremd, einmal leer
    for (int platz = 0; platz < 32; platz++)
        for (int leer = 0; leer < 2; leer++) {
            kalt(0.3);
            for (int i = 0; i < 256; i++) S.ee[i] = i < 192 && leer ? 0xFF : (uint8_t)(i * 7 + 3) & 0x0F;
            S.ee[192 + 2 * platz] = 100;
            S.ee[193 + 2 * platz] = (uint8_t)~100;
            if (!fremd_start(platz % 9, true)) return false;
            for (int i = 0; i < 256; i++) S.ee[i] = i < 192 && leer ? 0xFF : (uint8_t)(i * 7 + 3) & 0x0F;
            S.ee[192 + 2 * platz] = 100;
            S.ee[193 + 2 * platz] = (uint8_t)~100;
            if (!fremd_start(platz % 9, false)) return false;
        }
    // Einstellungen fremd, Ring ganz leer: Die Maschine war in Betrieb, „neu“ ist sie nicht
    kalt(0.3);
    for (int i = 0; i < 192; i++) S.ee[i] = (uint8_t)(i * 7 + 3) & 0x0F;
    return fremd_start(0, true);
}
static bool w_pumpe(void)                     // zwei lange Bezüge hintereinander: Pause, danach wieder frei
{
    warm();
    if (!bis_bereit()) return false;
    for (int i = 0; i < 3; i++) {
        S.m.hebel = true;
        sim(100);
        S.m.hebel = false;
        sim(0.5);
    }
    if (S.pumpe_ms < 238000 || S.pumpe_ms > 242000 || !or_pumpe_pause) return false;
    if (!(S.st.fehler_aktiv & (1u << RR_F_PUMPE_PAUSE)) || or_verriegelt || !or_betrieb()) return false;
    S.m.hebel = true;
    sim(1);
    if (S.aus & (OR_A_PUMPE | OR_A_EV_R)) return false;
    S.m.hebel = false;
    if (!SIM_BIS(!or_pumpe_pause, 300)) return false;
    S.m.hebel = true;
    sim(1);
    return (S.aus & OR_A_PUMPE) != 0;
}
static bool w_hebel(void)                     // Hebel bleibt oben oder sein Schalter klebt
{
    warm();
    ee_einst(RR_E_AUTO_STANDBY_MIN, 5);
    if (!bis_bereit()) return false;
    S.m.hebel = true;
    sim(119);
    if (!(S.aus & OR_A_PUMPE)) return false;
    sim(2);
    if ((S.aus & OR_A_PUMPE) || !(S.st.fehler_aktiv & (1u << RR_F_PUMPE_PAUSE))) return false;
    if (or_zustand == RR_Z_BEZUG) return false;
    sim(310);                                 // ein klebender Hebel hält Auto-Standby nicht auf
    return or_zustand == RR_Z_STANDBY && !or_verriegelt;
}
static bool w_einlass(void)                   // Einlassventil fällt aus der Ansteuerung: Pumpe darf nicht laufen
{
    warm();
    if (!bis_bereit()) return false;
    S.m.hebel = true;
    sim(1);
    or_test_einlass = 1;
    sim(1);
    or_test_einlass = 0;
    return S.inv == 0;
}
static bool w_ablauf(void)                    // Abschnitt übersprungen: keine Watchdog-Freigabe
{
    warm();
    if (!bis_bereit()) return false;
    S.wd_fehlt = 0;
    or_test_sprung = 1;
    sim(1);
    or_test_sprung = 0;
    return S.wd_fehlt == 100;
}

#include "anz_test.c"
#include "service_test.c"
#include "sicher_test.c"
#include "roh_test.c"

static const struct {
    int schalter;
    const char *name;
    bool (*lauf)(void);
} waechter[] = {
    {RR_F_NTC_KAFFEE, "F01 Fühler Kaffee offen/kurz", w_ntc_k},
    {RR_F_NTC_DAMPF, "F02 Fühler Dampf offen/kurz", w_ntc_d},
    {RR_F_UEBERTEMP_KAFFEE, "F04 Übertemperatur Kaffee", w_ueber_k},
    {RR_F_UEBERTEMP_DAMPF, "F05 Übertemperatur Dampf", w_ueber_d},
    {RR_F_KEIN_ANSTIEG_KAFFEE, "F06 Heizen ohne Wirkung Kaffee", w_wirkung_k},
    {RR_F_KEIN_ANSTIEG_DAMPF, "F07 Heizen ohne Wirkung Dampf", w_wirkung_d},
    {RR_F_TROCKEN_KAFFEE, "F08 Anstieg zu schnell Kaffee (trocken)", w_trocken_k},
    {RR_F_TROCKEN_DAMPF, "F09 Anstieg zu schnell Dampf (trocken)", w_trocken_d},
    {RR_F_SSR_KLEBT_KAFFEE, "F10 SSR Kaffee klebt", w_klebt_k},
    {RR_F_SSR_KLEBT_DAMPF, "F11 SSR Dampf klebt", w_klebt_d},
    {RR_F_FUELLZEIT, "F12 Füllzeit (Sonde ab 102 °C falsch trocken)", w_fuellzeit},
    {OR_P_KURZ, "F12 kurze Füllzeit im heißen Kessel", w_kurz},
    {OR_P_KONTO, "F12 Summe (Sonde flattert)", w_konto},
    {OR_P_MARKE, "F12 Füllmarke (12 × Aus/Ein im Füllen)", w_marke},
    {OR_P_MARKE, "F12 übersteht Netz-Aus", w_frage},
    {OR_P_KALT, "F12 Quittieren bei defektem Dampffühler", w_f12_fuehler},
    {OR_P_LIVE, "Quittieren prüft die Ursache live (F05, F12, F13)", w_live},
    {OR_P_STOP, "BEZUG_STOP mit Hebel oben: Standby kommt", w_stop},
    {OR_P_DOPPEL, "Befehl nach Überlauf der Folge wird ausgeführt", w_doppel},
    {RR_F_SONDE, "F13 Sonde ohne Messung", w_sonde},
    {RR_F_LECK, "F14 Lecksensor nass", w_leck},
    {RR_F_WASSERMANGEL, "F19 Tank leer", w_tank},
    {RR_F_NEUSTART, "F20 Neustart durch Watchdog/Unterspannung", w_neustart},
    {RR_F_KEINE_KENNLINIE, "F21 keine Kennlinie", w_kennlinie},
    {OR_P_EINRICHT, "Einrichtung offen: keine Last", w_einricht},
    {RR_F_EINSTELLUNGEN, "F22 Einstellungen (EEPROM, RAM, Schreibfehler)", w_einst},
    {OR_P_FREMD, "fremdes EEPROM: nie „nie gefüllt“", w_fremd},
    {RR_F_PUMPE_PAUSE, "F25 Pumpenhöchstzeit", w_pumpe},
    {OR_P_HEBEL, "F25 hängender Hebel", w_hebel},
    {OR_P_EINLASS, "Pumpe nur mit offenem Einlass", w_einlass},
    {OR_P_ABLAUF, "Programmablaufkontrolle", w_ablauf},
    {OR_P_ZEIT, "Zeitgeber steht", w_zeit},
    {OR_P_AUSGANG, "Ausgang im RAM verfälscht", w_ausgang},
    {OR_P_LOSE_K, "K3 Fühler Kaffee löst sich", w_lose_k},
    {OR_P_LOSE_D, "K3 Fühler Dampf löst sich", w_lose_d},
    {OR_P_STEHT, "K3 Fühlerwert Kaffee steht", w_steht_k},
    {OR_P_STEHT, "K3 Fühlerwert Dampf steht", w_steht_d},
    {OR_P_LOSE_K, "K3 Fühler Kaffee, Bezüge in kurzer Folge", w_folge_k},
    {OR_P_STEHT, "K3 Fühler Dampf, Bezüge in kurzer Folge", w_folge_d},
    {OR_P_AUSGESETZT, "N10 Dampfentnahme verriegelt nicht", w_dampfen},
    {OR_P_HAELT, "K2 SSR Dampf klebt, Ventil hält die Temperatur", w_haelt},
    {OR_P_MERKEN, "H1 Fehler übersteht Netz-Aus", w_merken},
    {OR_P_NETZAUS, "H5 F10/F11 erst nach Netz-Aus quittierbar", w_netzaus},
    {OR_P_TAUSCH, "K4 Fühler nachträglich vertauscht", w_tausch},
    {OR_P_OFFSET, "H3 feste Grenze trotz Offset", w_offset},
    {OR_P_LADER, "H6 kein Lader bei klebendem SSR", w_lader},
    {OR_P_STUNDE, "N1 Füllzeit je Stunde", w_stunde},
    {OR_P_KIPP, "N11 Fehler im RAM gelöscht", w_kipp},
    {OR_P_ROH, "Roh-Modus am Display: keine Last", w_roh},
};

// Was die HAL vom Kern bekommt und ihm gibt (or_kern.h)
static void test_naht(void)
{
    printf("Naht zur HAL: Taktkorrektur, Rahmenzähler, Werte der HAL\n");
    sim_neu(20, 20, 1.4);                          // leeres EEPROM: keine Korrektur
    hd_werte();
    sim_start(4);
    PRUEF_GL(or_takt_korrektur(), 0);
    PRUEF(or_hd.srs == 0x82 && or_hd.icstrm == 0x66 && or_hd.uuid[7] == 0xA7 && or_hd.prog_crc == 0x89ABCDEFu);   // or_init() lässt sie stehen
    sim(2);
    PRUEF_GL(einst(RR_E_TAKT_KORREKTUR, 31), RR_GRENZE);
    PRUEF_GL(einst(RR_E_TAKT_KORREKTUR, -30), RR_OK);
    PRUEF_GL(or_takt_korrektur(), -30);
    sim(8);
    sim_start(4);
    PRUEF_GL(or_takt_korrektur(), -30);            // übersteht den Neustart
    S.ee[10] ^= 1;                                 // die einzige Kopie ist kaputt: ohne Korrektur weiter
    sim_start(4);
    PRUEF_GL(or_takt_korrektur(), 0);
    warm();
    PRUEF(bis_bereit());
    PRUEF_GL(einst(RR_E_TAKT_KORREKTUR, 10), RR_FALSCHER_ZUSTAND);
    uint8_t vor = or_rahmen_esp;                   // zählt nur gültige Rahmen, unbekannte Typen eingeschlossen
    s3_senden(RR_HERZ, NULL, 0);
    s3_senden(0x7E, NULL, 0);
    sim_schritt();
    PRUEF((uint8_t)(or_rahmen_esp - vor) == 2 || (uint8_t)(or_rahmen_esp - vor) == 3);   // dazu höchstens ein HERZ des Prüfstands
    S.s3 = false;
    vor = or_rahmen_esp;
    for (int i = 0; i < 400; i++) or_empfang((uint8_t)(i % 17 ? 0x55 + i : 0));
    sim(0.1);
    PRUEF_GL(or_rahmen_esp, vor);
    memset(&or_hd, 0, sizeof(or_hd));
}

static void test_waechter(void)
{
    printf("Wächter: eingespeister Fehler, dahinter die Gegenprobe mit abgeschaltetem Wächter\n");
    for (size_t i = 0; i < sizeof(waechter) / sizeof(*waechter); i++) {
        or_test_aus = or_test_aus2 = 0;
        bool an = waechter[i].lauf();
        bool sauber = S.inv == 0 && S.rahmen_falsch == 0;
        *(waechter[i].schalter < 32 ? &or_test_aus : &or_test_aus2) = 1u << waechter[i].schalter % 32;
        bool aus = waechter[i].lauf();
        or_test_aus = or_test_aus2 = 0;
        or_test_einlass = or_test_sprung = 0;
        geprueft += 2;
        if (!an || !sauber || aus) fehler++;
        printf("  %-50s %s, Gegenprobe %s%s\n", waechter[i].name, an ? "greift" : "GREIFT NICHT", aus ? "BLEIBT GRÜN" : "rot",
               sauber ? "" : " (Invariante verletzt)");
    }
}

static void test_sonstige_waechter(void)
{
    printf("Watchdog-Freigabe, Zeitüberlauf, Verspätung\n");
    // Freigabe gilt nur einmal je Takt
    warm();
    PRUEF(bis_bereit());
    PRUEF(!or_wdog_frei());
    // Zeit läuft über 32 Bit und über 16 Bit, dabei Bezug und Regeln
    warm();
    S.jetzt = 0xFFFFFFFFu - 40000u;
    S.jetzt -= S.jetzt % 10;
    PRUEF(bis_bereit());
    S.m.hebel = true;
    sim(60);
    S.m.hebel = false;
    sim(1);
    PRUEF(letztes(RR_EV_BEZUG_ENDE) && abs(letztes(RR_EV_BEZUG_ENDE)->a - 600) <= 1);
    sim(30);
    PRUEF(or_betrieb() && !or_verriegelt);
    SAUBER();
    // Hauptschleife stockt: 250 ms Pause je Sekunde, die Füllzeit zählt trotzdem richtig, kein Fehlalarm am Fühler
    if (heiss_trocken()) {
        uint32_t e0 = 0;
        bool offen = false;
        while (!or_verriegelt && S.jetzt < 60000) {
            if (S.jetzt % 1000 == 0) S.jetzt += 250;
            sim_schritt();
            if ((S.aus & OR_A_EV_C) && !offen) {
                offen = true;
                e0 = S.jetzt;
            }
        }
        PRUEF(verriegelt(RR_F_FUELLZEIT) && S.jetzt - e0 < 10600);
    } else PRUEF(!"Vorbereitung");
    // Zwei Läufe hintereinander sind gleich, egal was vorher im RAM stand (or_init() setzt alles)
    uint64_t summe[2] = {0, 0};
    for (int l = 0; l < 2; l++) {
        if (l) (void)w_marke();               // Zustand gründlich verschmutzen
        kalt(0.6);
        sim_start(1);
        for (int i = 0; i < 6000; i++) {
            if (i == 4000) S.m.hebel = true;
            sim_schritt();
            summe[l] = summe[l] * 31u + S.aus + (uint16_t)or_t[0] + or_stell[0] + (uint64_t)S.bytes;
        }
    }
    PRUEF(summe[0] == summe[1]);
}

// ------------------------------------------------------------------ Spur für den S08-Simulator
// <Name>.ein: Zahl der Takte (2), Startzeit (4), Reset-Ursache (1), je Takt Zeit 4, ADC 2 × 2, Sonden 2, Sonde roh 2, Hebel 1, Anzahl RX 1, RX,
// Anzahl vom Display 1, Bytes vom Display.
// Bit 7 im Byte des Hebels: vor diesem Takt war das Netz aus, or_init(1). Beide Seiten führen das EEPROM wirklich.
// <Name>.soll: je Takt Ausgang 1, Watchdog 1, Anzahl TX 1, TX, Anzahl zum Display 1, Bytes zum Display.
// Der Simulator liest 0xFF nicht richtig, darum steht für 0xFE und 0xFF in der Datei 0xFE und dahinter 0 oder 1
static void ein_schreiben(const uint8_t *p, size_t n, FILE *f)
{
    for (size_t i = 0; i < n; i++) {
        if (p[i] >= 0xFE) fputc(0xFE, f), fputc(p[i] - 0xFE, f);
        else fputc(p[i], f);
    }
}
// Ablauf 1: Maschine am Modell mit Füllen, Bezug, Eco, klebendem SSR, Fühlerbruch, allen Schlüsseln. Ablauf 2: Zufall
static int befehl_zu_takt(int i, uint8_t *nutz, size_t *m)
{
    *m = 0;
    if (i == 5) return *m = rr_pack_hallo(1, nutz), RR_HALLO;
    if (i == 120) return *m = rr_pack_befehl(RR_B_SERVICE, 1, nutz), RR_BEFEHL;
    if (i == 122) return *m = rr_pack_befehl(RR_B_AUSGANG, RR_A_PUMPE << 8 | 1, nutz), RR_BEFEHL;
    if (i == 140) return *m = rr_pack_befehl(RR_B_SERVICE, 0, nutz), RR_BEFEHL;
    if (i >= 142 && i < 149) {                // Roh-Modus: Werte ins RAM ab 8000, dazwischen lesen, dann Schluss
        uint16_t wort[58];
        for (int k = 0; k < 58; k++) wort[k] = (uint16_t)(i * 77 + k * 911);
        *m = i == 148 ? 0 : i % 3 ? (size_t)t5_schreiben(nutz, (uint16_t)(0x8000 + 58 * (i - 142)), wort, 58) : (size_t)t5_lesen(nutz, 0x1001, 8);
        return RR_ANZ_ROH;
    }
    if (i == 5650) return *m = rr_pack_befehl(RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE, nutz), RR_BEFEHL;
    if (i % 100 == 33) {
        uint16_t wort[RR_ANZ_WORTE];
        for (int k = 0; k < RR_ANZ_WORTE; k++) wort[k] = (uint16_t)(i * 31 + k * 773);
        return *m = rr_pack_anz_schreiben(0x3000, wort, RR_ANZ_WORTE, nutz), RR_ANZ_SCHREIBEN;
    }
    if (i == 1234 || i == 1254) {             // VP + Länge liefe auf dem S08 über (int hat dort 16 Bit). Am Host fällt das nie auf
        memset(nutz, 0x5A, 2 + 2 * RR_ANZ_WORTE);
        nutz[0] = i == 1234 ? 0xE0 : 0xFF;
        nutz[1] = 0xFF;
        return *m = 2 + 2 * RR_ANZ_WORTE, RR_ANZ_SCHREIBEN;
    }
    if (i % 1000 == 777) return RR_DIAG_LESEN;
    if (i % 100 == 77) return *m = rr_pack_befehl(RR_B_ANZEIGE_SEITE, 25 + i / 100 % 3, nutz), RR_BEFEHL;
    if (i == 150) return *m = rr_pack_einst_schreiben(RR_E_KENNLINIE_BELEGT, 1, nutz), RR_EINST_SCHREIBEN;
    if (i == 155) return *m = rr_pack_befehl(RR_B_EIN, 0, nutz), RR_BEFEHL;
    if (i > 200 && i < 200 + RR_E_ANZAHL * 2 && i % 2)
        return *m = rr_pack_einst_lesen((uint16_t)((i - 200) / 2), nutz), RR_EINST_LESEN;
    if (i == 400) return *m = rr_pack_einst_schreiben(RR_E_SOLL_KAFFEE, 9050, nutz), RR_EINST_SCHREIBEN;
    if (i == 401) return *m = rr_pack_einst_schreiben(RR_E_K_KD, 200000, nutz), RR_EINST_SCHREIBEN;
    if (i == 3000) return *m = rr_pack_befehl(RR_B_ECO, 1, nutz), RR_BEFEHL;
    if (i == 3300) return *m = rr_pack_befehl(RR_B_ECO, 0, nutz), RR_BEFEHL;
    return i % 20 == 0 ? RR_HERZ : -1;
}
// Beide Heizungen zugleich (Heizsumme 200 %): erst Ruhe mit Kontrollpulsen, dann Bezüge bei offenem Dampfhahn
static int befehl_beide(int i, uint8_t *nutz, size_t *m)
{
    *m = 0;
    if (i == 5) return *m = rr_pack_hallo(1, nutz), RR_HALLO;
    if (i == 150) return *m = rr_pack_einst_schreiben(RR_E_KENNLINIE_BELEGT, 1, nutz), RR_EINST_SCHREIBEN;
    if (i == 160) return *m = rr_pack_einst_schreiben(RR_E_HEIZ_SUMME, 200, nutz), RR_EINST_SCHREIBEN;
    if (i == 170) return *m = rr_pack_befehl(RR_B_EIN, 0, nutz), RR_BEFEHL;
    return i % 20 == 0 ? RR_HERZ : -1;
}
static int32_t zufallswert(const rr_einst_info_t *x)
{
    int64_t weite = (int64_t)x->max - x->min + 1;
    switch (rand() % 8) {
    case 0: return x->min;
    case 1: return x->max;
    case 2: return (int32_t)((uint32_t)rand() * 3u);
    case 3: return x->werk;
    default: return (int32_t)(x->min + ((int64_t)rand() * 4096 + rand()) % weite);
    }
}
static int befehl_zufall(uint8_t *nutz, size_t *m)
{
    static const uint8_t oft[] = {RR_B_EIN, RR_B_EIN, RR_B_QUITTIEREN, RR_B_QUITTIEREN, RR_B_STANDBY, RR_B_ECO,
                                  RR_B_BEZUG_STOP, RR_B_ABBRUCH, RR_B_WERKSEINSTELLUNG, RR_B_ZEIT, RR_B_SPUELEN, 99};
    int w = rand() % 100;
    *m = 0;
    if (rand() % (OR_ROH_AN ? 12 : 4000) == 0) {
        *m = rand() % 20 ? (size_t)(1 + rand() % RR_ANZ_ROH_MAX) : 0;
        for (size_t k = 0; k < *m; k++) nutz[k] = (uint8_t)rand();
        return RR_ANZ_ROH;
    }
    if (w == 0) return *m = rr_pack_hallo(1, nutz), RR_HALLO;
    if (w == 99) {
        uint16_t wort[RR_ANZ_WORTE];
        for (int k = 0; k < RR_ANZ_WORTE; k++) wort[k] = (uint16_t)rand();
        uint16_t v = rand() % 4 ? (uint16_t)(0x3000 + rand() % 4096) : (uint16_t)(0x1100 + rand() % 40);
        return *m = rr_pack_anz_schreiben(v, wort, (uint8_t)(1 + rand() % RR_ANZ_WORTE), nutz), RR_ANZ_SCHREIBEN;
    }
    if (w == 98) return RR_DIAG_LESEN;
    if (w >= 94) {
        static const uint8_t neu[] = {RR_B_SERVICE, RR_B_SERVICE, RR_B_AUSGANG, RR_B_AUSGANG, RR_B_AUSGANG, RR_B_AUSGANG,
                                      RR_B_ANZEIGE_SEITE, RR_B_ANZEIGE_KALENDER, RR_B_ORTSZEIT, RR_B_ANZEIGE_LICHT,
                                      RR_B_ANZEIGE_SCHONER};
        uint8_t b = neu[(size_t)rand() % sizeof(neu)];
        int32_t arg = b == RR_B_ORTSZEIT ? (int32_t)(rand() & 0x7FFFFFFF) : b == RR_B_AUSGANG ? rand() % 6 << 8 | (rand() % 8 != 0)
                      : b == RR_B_ANZEIGE_SEITE ? rand() % 40 : b == RR_B_ANZEIGE_LICHT ? (int32_t)(rand() & 0xFFFFFF)
                      : b == RR_B_ANZEIGE_SCHONER ? (rand() % 8 ? 60 : rand() % 5000) | (rand() % 70) << 16 : rand() % 8 != 0;
        return *m = rr_pack_befehl(b, arg, nutz), RR_BEFEHL;
    }
    if (w < 8) {
        uint8_t b = oft[(size_t)rand() % sizeof(oft)];
        int32_t arg = b == RR_B_WERKSEINSTELLUNG && rand() % 8 == 0 ? RR_WERK_MAGIE : rand() % 3 ? 0 : rand() % 34;
        return *m = rr_pack_befehl(b, arg, nutz), RR_BEFEHL;
    }
    if (w < 12) {
        uint16_t k = (uint16_t)(rand() % (RR_E_ANZAHL + 2));
        if (rand() % 4 == 0) k = RR_E_KENNLINIE_BELEGT;
        const rr_einst_info_t *x = rr_einst_info(k);
        if (x && rand() % 4) return *m = rr_pack_einst_schreiben(k, k == RR_E_KENNLINIE_BELEGT ? 1 : zufallswert(x), nutz), RR_EINST_SCHREIBEN;
        return *m = rr_pack_einst_lesen(k, nutz), RR_EINST_LESEN;
    }
    return w < 20 ? RR_HERZ : -1;
}
static void eingaenge_zufall(int i)
{
    static int32_t w[2], ziel[2], lauf[2];
    for (int k = 0; k < 2; k++) {
        if (i == 0) w[k] = 40000;            // Kaffee 72 °C, Dampf 80 °C (or_ntc_tabelle.h)
        if (i % 400 == 0) {                   // alle 4 s neue Richtung, selten ein Sprung, offen oder kurz
            ziel[k] = rand() % 6 ? 36000 + rand() % 12000 : 5000 + rand() % 58000;
            if (i % 6000 < 1500) ziel[k] = 58000, lauf[k] = 200;   // ab und zu kalt: Erstfüllung und Quittieren von F12
            lauf[k] = rand() % 6 ? 1 + rand() % 3 : 3000;
            // Kaffee mit 96 °C über Soll und Dampf bei 112 bis 119 °C, sonst bekommt der Dampfkessel nichts
            if (i % 8000 >= 5000) ziel[k] = k ? 24300 + rand() % 2900 : 26000, lauf[k] = 3000;
            if (rand() % 12 == 0) ziel[k] = rand() % 2 ? 65520 : 0, lauf[k] = 9000;
        }
        int32_t d = ziel[k] - w[k];
        w[k] += d > lauf[k] ? lauf[k] : d < -lauf[k] ? -lauf[k] : d;
        or_ein.adc[k] = (uint16_t)(w[k] < 0 ? 0 : w[k] > 65520 ? 65520 : w[k]);
        if (rand() % 50 == 0) or_ein.adc[k] = (uint16_t)(rand() % 65536);   // Störspitze
    }
    if (rand() % 300 == 0) or_ein.sonde[0] = (uint8_t)(rand() % 2 ? RR_S_NASS : rand() % 3 ? RR_S_TROCKEN : rand() % 4);
    if (rand() % 500 == 0) or_ein.sonde[1] = (uint8_t)(rand() % 4);
    or_ein.sonde_roh[0] = (uint16_t)rand();
    if (rand() % 400 == 0) or_ein.hebel = (uint8_t)(rand() % 2);
}
// Berührungen am Display: im Ablauf ein Durchgang durch alles, was rechnet, im Zufall jede Taste auf jeder Seite
static void anz_zu_takt(int i, bool zufall)
{
    static const uint8_t gang[] = {1, 3, 3, 4, 2, 5, 6, 6, 7, 3, 5, 7, 8, 8, 47, 13, 14, 16, 18, 21, 23, 25, 9, 9, 10, 11};
    if (zufall) {
        if (rand() % 3000 == 0) D.da = false;
        if (!D.da && rand() % 300 == 0) anz_einschalten();
        if (rand() % 40 == 0) taste((uint16_t)(rand() % 20 ? 1 + rand() % 48 : rand()));
        if (rand() % 200 == 0) blaettern((uint16_t)(rand() % 100));
    } else if (i >= 700 && i % 40 == 0 && (size_t)(i - 700) / 40 < sizeof(gang)) taste(gang[(i - 700) / 40]);
}
static void spur_schreiben(const char *name, int art, int takte)   // art 0 = Ablauf, 1 = Zufall, 2 = der Kaffeefühler bleibt stehen, 3 = beide Heizungen
{
    const bool zufall = art == 1;
    char pfad[600];
    snprintf(pfad, sizeof(pfad), "%s.ein", name);
    FILE *f = fopen(pfad, "wb");
    snprintf(pfad, sizeof(pfad), "%s.soll", name);
    FILE *g = fopen(pfad, "wb");
    if (!f || !g) {
        PRUEF(!"Spurdatei");
        return;
    }
    sim_neu(80, 85, 0.97);                    // leeres EEPROM, der Ablauf belegt die Kennlinie per Protokoll
    if (zufall) S.jetzt = 0xFFFFFFFFu - 80005u;   // Zeit läuft in der Spur über
    anz_einschalten();
    D.verlust = zufall ? 20 : 0;
    uint8_t kopf[8] = {(uint8_t)takte, (uint8_t)(takte >> 8), (uint8_t)(takte >> 16), (uint8_t)S.jetzt, (uint8_t)(S.jetzt >> 8), (uint8_t)(S.jetzt >> 16),
                       (uint8_t)(S.jetzt >> 24), 1};
    ein_schreiben(kopf, sizeof(kopf), f);
    hd_werte();
    sim_start(1);
    long je_ausgang[8] = {0}, zustaende = 0, gesehen = 0;
    int klebt_n = 0, neustarts = 0;
    long roh_takte = 0, beide = 0, pulse = 0;
    uint8_t puls_alt = 0;
    for (int i = 0; i < takte; i++) {
        uint8_t nutz[RR_NUTZ_MAX], rx[RR_LEITUNG_MAX], tx[256], ax[sizeof(D.ant)];
        size_t n = 0, m = 0;
        int typ = zufall ? befehl_zufall(nutz, &m) : art == 3 ? befehl_beide(i, nutz, &m) : befehl_zu_takt(i, nutz, &m);
        if (art == 2 && typ == RR_ANZ_ROH) typ = -1;   // der Roh-Modus steckt in den beiden anderen Spuren
        if (typ >= 0) n = rr_rahmen_bauen((uint8_t)typ, (uint8_t)i, nutz, m, rx);
        if (zufall) {
            if (n && rand() % 20 == 0) rx[(size_t)rand() % n] ^= (uint8_t)(1u << (rand() % 8));
            if (rand() % 60 == 0) S.jetzt += (uint32_t)(rand() % 40) * 10;
            eingaenge_zufall(i);
            or_ein.jetzt_ms = S.jetzt;
        } else {
            if (art == 2 && i == 9000) S.lose_tau[0] = 60, S.lose_t[0] = 91;
            S.m.hebel = art == 0 && i > 1500 && i < 2600;
            if (art == 3) {
                S.dampf_gs = i >= 300000 ? .75 : 0;
                S.m.hebel = i >= 300000 && i % 6000 < 4000;
            }
            if (art >= 2) goto ohne;
            if (i == 3600) S.m.pegel = 0.9;   // Nachfüllen
            if (i == 4600) S.m.ssr_klebt[1] = true;
            if (i == 5200) S.m.ntc_offen[0] = true;
            if (i == 5400) S.m.ntc_offen[0] = false;
        ohne:
            eingaenge_fuer_spur();
        }
        // F10/F11 lassen sich nur nach Netz-Aus quittieren (H5). Ohne das stünde die Zufallsspur ab dem ersten still. Dazu ab und zu so
        bool netz = zufall && (i % 7000 == 6999 || ((or_verriegelt & (OR_BIT32(RR_F_SSR_KLEBT_KAFFEE) | OR_BIT32(RR_F_SSR_KLEBT_DAMPF))) && ++klebt_n >= 80));
        if (netz) klebt_n = 0;
        uint8_t satz[14] = {(uint8_t)S.jetzt, (uint8_t)(S.jetzt >> 8), (uint8_t)(S.jetzt >> 16), (uint8_t)(S.jetzt >> 24),
                            (uint8_t)or_ein.adc[0], (uint8_t)(or_ein.adc[0] >> 8), (uint8_t)or_ein.adc[1],
                            (uint8_t)(or_ein.adc[1] >> 8), or_ein.sonde[0], or_ein.sonde[1], (uint8_t)or_ein.sonde_roh[0],
                            (uint8_t)(or_ein.sonde_roh[0] >> 8), (uint8_t)(or_ein.hebel | netz << 7), (uint8_t)n};
        ein_schreiben(satz, sizeof(satz), f);
        ein_schreiben(rx, n, f);
        if (netz) or_init(1), neustarts++;
        for (size_t k = 0; k < n; k++) or_empfang(rx[k]);
        anz_zu_takt(i, zufall);
        uint8_t an = (uint8_t)anz_holen(ax);
        if (zufall && rand() % 100 == 0) ax[an++] = (uint8_t)rand();
        if (zufall && an && rand() % 50 == 0) ax[rand() % an] ^= (uint8_t)(1u << (rand() % 8));
        ein_schreiben(&an, 1, f);
        ein_schreiben(ax, an, f);
        for (int k = 0; k < an; k++) or_anz_empfang(ax[k]);
        uint8_t a = or_takt();
        uint8_t w = or_wdog_frei();
        int t = 0;
        int16_t b;
        while (t < 255 && (b = or_senden()) >= 0) tx[t++] = (uint8_t)b;
        uint8_t soll[3] = {a, w, (uint8_t)t};
        fwrite(soll, 1, 3, g);
        fwrite(tx, 1, (size_t)t, g);
        for (t = 0; t < 255 && (b = or_anz_senden()) >= 0; t++) {
            tx[t] = (uint8_t)b;
            anz_geben((uint8_t)b);
        }
        fputc(t, g);
        fwrite(tx, 1, (size_t)t, g);
        if (or_eeprom_auftrag()) {
            S.ee[or_ee_adr] = or_ee_daten[0];
            S.ee[or_ee_adr + 1] = or_ee_daten[1];
            or_eeprom_fertig(1);
        }
        for (int k = 0; k < 8; k++) je_ausgang[k] += a >> k & 1;
        zustaende |= 1L << or_zustand;
        beide += (a & OR_A_SSR_KAFFEE) && (a & OR_A_SSR_DAMPF);
        pulse += or_puls && !puls_alt;
        puls_alt = or_puls;
        roh_takte += OR_ROH_AN;
        gesehen |= (long)or_verriegelt;
        spur_modell(a);
    }
    fclose(f);
    fclose(g);
    printf("Spur %s: %d Takte, davon Pumpe %ld, EV.C %ld, SSR %ld/%ld; Zustände %04lx, Fehler %07lx; beide Heizungen zugleich %.1f s, %ld Kontrollpulse; Display %ld Rahmen, %ld Tasten, %ld Takte im Roh-Modus\n",
           art == 3 ? "Beide Heizungen" : art == 2 ? "Fühler steht" : zufall ? "Zufall" : "Ablauf", takte, je_ausgang[0], je_ausgang[1], je_ausgang[4], je_ausgang[5], zustaende, gesehen, beide / 100.0, pulse,
           D.rahmen, D.tasten, roh_takte);
    PRUEF(D.rahmen > takte / 20 && (art >= 2 || roh_takte >= 5));
    // Die Spur taugt nur, wenn sie alle Ausgänge und das Wichtige wirklich berührt
    PRUEF(!zufall || (__builtin_popcountl(gesehen) >= 5 && neustarts >= 1));
    if (art == 2) {
        PRUEF_GL(gesehen, 1L << RR_F_KEIN_ANSTIEG_KAFFEE);
        return;
    }
    if (art == 3) {
        PRUEF(!gesehen && beide > 10000 && pulse >= 3);
        return;
    }
    PRUEF(je_ausgang[0] > 100 && je_ausgang[1] > 100 && je_ausgang[4] > 100 && je_ausgang[5] > 50);
}

int main(int argc, char **argv)
{
    srand(1);
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc > 1) {
        spur_schreiben(argv[1], argc > 2 ? atoi(argv[2]) : 0, argc > 3 ? atoi(argv[3]) : 6000);
        return fehler != 0;
    }
    if (getenv("OR_LEISTUNG")) sim_leistung = atof(getenv("OR_LEISTUNG"));
    if (getenv("OR_NUR_ROH")) {              // zum Entwickeln: 5 s statt 2 min
        PRUEF(w_roh());
        or_test_aus2 = 1u << (OR_P_ROH - 32);
        PRUEF(!w_roh());
        or_test_aus2 = 0;
        test_roh();
        printf("%d geprüft, %d Fehler\n", geprueft, fehler);
        return fehler != 0;
    }
    if (getenv("OR_NUR_ANZEIGE")) {          // ebenso, nur das große Display
        test_anzeige();
        printf("%d geprüft, %d Fehler\n", geprueft, fehler);
        return fehler != 0;
    }
    test_rechnen();
    test_protokoll();
    test_aufheizen();
    test_betrieb();
    test_verbindung();
    test_neustart();
    test_einrichtung();
    test_eeprom();
    test_steht_nicht();
    test_spaet();
    test_bezug_heizt();
    test_pumpe_grenze();
    test_ring_defekt();
    test_naht();
    test_waechter();
    test_sonstige_waechter();
    test_anzeige();
    test_roh();
    test_service();
    test_ende();
    test_quittieren();
    test_eco();
    test_sicher();
    test_quittieren_lose();
    test_runde3();
    test_soll_begrenzt();
    test_tiefes_soll();
    test_mitgewaermt();
    test_steigt();
    test_traege();
    test_nah_an_der_heizung();
    test_pause_beim_fuellen();
    test_durchwaermen();
    test_puls_dauer();
    test_flattert_heiss();
    test_stunde();
    test_hahn_offen();
    test_servicehahn();
    test_bezug_in_pause();
    test_entnahme();
    test_hundert();
    printf("%d geprüft, %d Fehler\n", geprueft, fehler);
    return fehler != 0;
}
