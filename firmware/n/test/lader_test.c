// Host-Test des Updates der Originalplatine (n_lader.c) mit der echten Anbindung (n_cn4.c, n_platine.c, n_regel.c) gegen den
// nachgebauten Chip aus lader_chip.h: gerader Weg, nur im Standby, nur die richtige Platine, verstimmter Takt, Rettung beim
// Einschalten, Strom weg an jeder Stelle, gestörte Rahmen, Neustart des ESP, Abbruch zu jeder Zeit. Nach jedem Unglück muss der
// nächste Versuch gelingen.
#include "lader_abbild.h"
#include "lader_chip.h"

static int fehler, pruefungen;
static char wo[160] = "";
#define PRUEFE(x)                                                                              \
    do {                                                                                       \
        pruefungen++;                                                                          \
        if (!(x)) {                                                                            \
            if (++fehler <= 40) printf("FEHLER %s:%d: %s [%s]\n", __FILE__, __LINE__, #x, wo); \
        }                                                                                      \
    } while (0)

static welt_t W;
static uint8_t KLEIN[1000], GROSS[NLA_ABBILD_MAX], ALT[2000];
static nla_abbild_t klein, gross;

static nla_abbild_t abbild(uint8_t *d, size_t n, uint16_t version, unsigned saat)
{
    nla_abbild_t a;
    const char *grund = NULL;
    lader_abbild_bauen(d, n, version, saat);
    if (!nla_abbild_pruefen(d, n, &a, &grund)) {
        printf("FEHLER: künstliches Abbild wird abgelehnt: %s\n", grund);
        exit(1);
    }
    return a;
}

static void ende(void *ctx, bool ok, const char *t)
{
    welt_t *w = ctx;
    w->enden++;
    w->letztes_ok = ok;
    snprintf(w->letztes, sizeof w->letztes, "%s", t);
}
static void esp_neu(welt_t *w)
{
    esp_start(w);
    w->l->ende = ende;
    w->l->ende_ctx = w;
}
static welt_t *welt_mit(bool freigabe)
{
    welt_init(&W, ALT, sizeof ALT, freigabe);
    esp_neu(&W);
    return &W;
}
static welt_t *welt(void) { return welt_mit(true); }

static bool zu_ende(welt_t *w, int64_t hoechstens)
{
    for (const int64_t bis = w->ms + hoechstens; w->ms < bis && nla_laeuft(w->l);) vor(w, 1);
    return !nla_laeuft(w->l);
}

static const char *los(welt_t *w, const nla_abbild_t *a)
{
    const char *g = nla_starten(w->l, a);
    if (!g) w->erlaubt = true;
    return g;
}

static bool laeuft_neu(const welt_t *w, const nla_abbild_t *a)
{
    return w->c.lage == PROGRAMM && memcmp(w->c.flash, a->d, a->n) == 0;
}

// Was nie passieren darf, egal wie es ausging
static void sauber(const welt_t *w)
{
    PRUEFE(w->c.ohne_zustimmung == 0);
    PRUEFE(w->c.einstieg_falsch == 0);
    PRUEFE(w->c.lage != PROGRAMM || programm_gut(&w->c));
}

// Nach jedem Unglück: Der nächste Versuch gelingt
static void neuversuch(welt_t *w, const nla_abbild_t *a)
{
    w->st.art = ST_KEINE;
    w->st.promille = 0;
    w->c.strom_weg_bei = 0;
    w->erlaubt = false;
    if (w->c.lage == AUS) strom(w, true);
    vor(w, 25000);                                // bei verstimmtem Takt findet er den Lader durch Zuhören
    PRUEFE(!nla_laeuft(w->l));
    PRUEFE(nla_modus(w->l) == (w->c.lage == PROGRAMM ? NLA_M_PROGRAMM : NLA_M_LADER));
    sauber(w);
    const char *g = los(w, a);
    PRUEFE(g == NULL);
    if (g) printf("       Neuversuch abgelehnt: %s\n", g);
    PRUEFE(zu_ende(w, 120000));
    PRUEFE(w->letztes_ok);
    if (!w->letztes_ok) printf("       Neuversuch: %s\n", w->letztes);
    PRUEFE(laeuft_neu(w, a));
    sauber(w);
}

// ------------------------------------------------------------------ Abbild
static void abbild_pruefen_test(void)
{
    static uint8_t d[NLA_ABBILD_MAX + 4];
    nla_abbild_t a;
    const char *g;
    snprintf(wo, sizeof wo, "Abbild");
    lader_abbild_bauen(d, NLA_ABBILD_MAX, 0x0203, 5);
    PRUEFE(nla_abbild_pruefen(d, NLA_ABBILD_MAX, &a, &g) && a.version == 0x0203 && a.n == NLA_ABBILD_MAX && a.d == d && a.crc == b32(d + 4));
#define NEIN(n, stueck)                                                                          \
    do {                                                                                         \
        g = NULL;                                                                                \
        const bool ja = nla_abbild_pruefen(d, n, &a, &g);                                        \
        PRUEFE(!ja && a.d == NULL && g && strstr(g, stueck));                                    \
        if (ja || !g || !strstr(g, stueck)) printf("       %s statt %s\n", g ? g : "-", stueck); \
        lader_abbild_bauen(d, 1000, 0x0203, 5);                                                  \
    } while (0)
    NEIN(NLA_ABBILD_MAX - 4, "unvollständig");
    NEIN(996, "unvollständig");
    NEIN(1004, "unvollständig");
    NEIN(NLA_ABBILD_MAX + 4, "größer");
    NEIN(0, "keine Software");
    NEIN(39, "keine Software");
    d[0] = 'r';
    NEIN(1000, "keine Software");
    memcpy(d, "S00F0000", 8);
    NEIN(1000, ".s19");
    d[15] = 2;
    lader_abbild_crc(d, 1000);
    NEIN(1000, "Aufbau");
    d[500] ^= 1;
    NEIN(1000, "beschädigt");
    d[4] ^= 1;
    NEIN(1000, "beschädigt");
    d[12] = 0xF8;                                 // Start im Lader
    lader_abbild_crc(d, 1000);
    NEIN(1000, "falsch gebaut");
    d[13] = 0x10;                                 // Start im Kopf
    lader_abbild_crc(d, 1000);
    NEIN(1000, "falsch gebaut");
    for (int i = 0; i < 8; i++) {                 // Sprungtabelle: Befehl und Ziel
        d[16 + 3 * i] = 0xCD;
        lader_abbild_crc(d, 1000);
        NEIN(1000, "falsch gebaut");
        d[17 + 3 * i] = 0xF8;
        lader_abbild_crc(d, 1000);
        NEIN(1000, "falsch gebaut");
    }
    PRUEFE(!nla_abbild_pruefen(NULL, 0, &a, &g));
}

// ------------------------------------------------------------------ Abläufe
static void gerade(void)
{
    snprintf(wo, sizeof wo, "gerader Weg");
    welt_t *w = welt();
    vor(w, 3000);
    PRUEFE(nla_modus(w->l) == NLA_M_PROGRAMM && !nla_aktiv(w->l) && nla_sperre(w->l) == NULL && nla_seit_ms(w->l) == -1);
    PRUEFE(n_regel_verbunden(&w->r));
    PRUEFE(los(w, &gross) == NULL && nla_laeuft(w->l));
    PRUEFE(nla_starten(w->l, &gross) != NULL);    // nie zwei zugleich
    int prozent = 0;
    bool rueckwaerts = false;
    const int64_t t0 = w->ms;
    while (nla_laeuft(w->l) && w->ms < t0 + 60000) {
        vor(w, 10);
        rueckwaerts = rueckwaerts || nla_prozent(w->l) < prozent;
        prozent = nla_prozent(w->l);
    }
    printf("  gerader Weg: 30720 Byte in %.1f s, %s\n", (double)(w->ms - t0) / 1000.0, w->letztes);
    PRUEFE(w->letztes_ok && w->enden == 1 && prozent == 100 && !rueckwaerts && nla_fehler(w->l) == NULL);
    PRUEFE(laeuft_neu(w, &gross) && w->c.beginn == 1 && w->c.schreiben == 240 && w->c.start == 1);
    PRUEFE(strcmp(nla_text(w->l), "Version 2.1 läuft") == 0);
    PRUEFE(w->baudwechsel == 0);
    vor(w, 3000);
    PRUEFE(n_regel_verbunden(&w->r) && w->r.hallo.fw_version == 0x0201 && !nla_aktiv(w->l));
    PRUEFE(nla_seit_ms(w->l) >= 2900 && nla_seit_ms(w->l) <= 3100);
    sauber(w);
    // Klein über groß
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok && laeuft_neu(w, &klein));
}

// H6: Im Zustand FEHLER kein Update, solange ein Kessel zu heiß ist oder ein SSR klebt. Der Lader hat keine Wächter
static void nicht_bei_heissem_fehler(void)
{
    static const int SPERRT[] = {RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF};
    for (int i = 0; i < 8; i++) {
        const int nr = SPERRT[i / 2];
        snprintf(wo, sizeof wo, "F%02d %s", nr, i % 2 ? "verriegelt" : "aktiv");
        welt_t *w = welt();
        w->c.zustand = RR_Z_FEHLER;
        *(i % 2 ? &w->c.fehler_verriegelt : &w->c.fehler_aktiv) = 1u << nr;
        vor(w, 3000);
        char nummer[8];
        snprintf(nummer, sizeof nummer, "F%02d", nr);
        const char *g = los(w, &klein);
        PRUEFE(g && strstr(g, nummer) && !nla_laeuft(w->l));
        PRUEFE(g && strstr(g, i < 4 ? "quittieren" : "Netzstecker ziehen"));
        vor(w, 3000);
        PRUEFE(w->c.beginn == 0 && w->c.einstieg_falsch == 0 && w->c.lage == PROGRAMM);
        sauber(w);
        // Der Fehler kommt erst nach dem letzten STATUS: Die Platine lehnt den Einstieg selbst ab
        w = welt();
        w->c.zustand = RR_Z_FEHLER;
        vor(w, 3000);
        PRUEFE(los(w, &klein) == NULL);
        *(i % 2 ? &w->c.fehler_verriegelt : &w->c.fehler_aktiv) = 1u << nr;
        w->c.status_ab = w->ms + 100000;          // kein STATUS mehr vor dem Befehl
        PRUEFE(zu_ende(w, 60000) && !w->letztes_ok && strstr(w->letztes, "Fehler") && w->enden == 1);
        PRUEFE(w->c.beginn == 0 && w->c.lage == PROGRAMM && !nla_aktiv(w->l));
        sauber(w);
    }
    // Andere Fehler sperren nicht
    snprintf(wo, sizeof wo, "F12");
    welt_t *w = welt();
    w->c.zustand = RR_Z_FEHLER;
    w->c.fehler_verriegelt = 1u << RR_F_FUELLZEIT;
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok);
}

static void nur_im_standby(void)
{
    for (int z = 0; z <= 13; z++) {
        const bool darf = z == RR_Z_STANDBY || z == RR_Z_FEHLER;
        snprintf(wo, sizeof wo, "Zustand %d", z);
        welt_t *w = welt();
        w->c.zustand = (uint8_t)z;
        vor(w, 3000);
        PRUEFE((los(w, &klein) == NULL) == darf);
        if (darf) {
            PRUEFE(zu_ende(w, 60000) && w->letztes_ok);
            sauber(w);
            continue;
        }
        vor(w, 5000);
        PRUEFE(w->c.beginn == 0 && w->c.lage == PROGRAMM && !nla_laeuft(w->l));
        sauber(w);
        // Eingeschaltet zwischen Knopf und Einstieg: Der Zustand zählt im Augenblick des Befehls
        w = welt();
        vor(w, 3000);
        PRUEFE(los(w, &klein) == NULL);
        w->l->zustand = (uint8_t)z;               // STATUS kam gerade noch an
        w->c.zustand = (uint8_t)z;
        PRUEFE(zu_ende(w, 60000) && !w->letztes_ok && strstr(w->letztes, "Standby"));
        PRUEFE(w->c.beginn == 0 && w->c.lage == PROGRAMM);
        sauber(w);
    }
    snprintf(wo, sizeof wo, "alter STATUS");
    welt_t *w = welt();
    vor(w, 3000);
    w->l->status_ms = w->ms - 1000;
    PRUEFE(los(w, &klein) != NULL);
}

static void falsche_platine(void)
{
    snprintf(wo, sizeof wo, "falsche Platine");
    for (int g = 0; g < 2; g++) {
        welt_t *w = welt();
        w->c.geraet = (uint8_t)g;
        vor(w, 3000);
        const char *t = los(w, &klein);
        PRUEFE(t && strstr(t, "nicht die Originalplatine"));
        PRUEFE(w->c.beginn == 0);
    }
    snprintf(wo, sizeof wo, "Rockets Software");
    welt_t *w = welt();
    w->c.rocket = true;
    vor(w, 30000);
    PRUEFE(nla_modus(w->l) == NLA_M_ORIGINAL && w->baudwechsel == 0 && w->gesendet == 0);
    const char *t = los(w, &klein);
    PRUEFE(t && strstr(t, "Rockets"));
    w = welt();                                   // sie meldet sich erst, während wir auf das Einschalten warten
    strom(w, false);
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL);
    vor(w, 5000);
    w->c.rocket = true;
    PRUEFE(zu_ende(w, 5000) && !w->letztes_ok && strstr(w->letztes, "Rockets"));
    snprintf(wo, sizeof wo, "Programm ohne Lader");
    w = welt();
    w->c.ohne_lader = true;
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 30000) && !w->letztes_ok && strstr(w->letztes, "CNP"));
    snprintf(wo, sizeof wo, "nicht an CN4");
    w = welt();
    strom(w, false);
    w->l->r.raus_blind = NULL;
    vor(w, 3000);
    PRUEFE(los(w, &klein) != NULL);
}

static void ohne_freigabe(void)
{
    snprintf(wo, sizeof wo, "ohne Sendefreigabe");
    for (int fall = 0; fall < 3; fall++) {        // Programm, Lader, stumm
        welt_t *w = welt_mit(false);
        w->c.stumm = fall == 2;
        if (fall == 1) {
            w->c.merker = true;
            neustart(w, false);
        }
        vor(w, 3000);
        if (los(w, &klein) == NULL) PRUEFE(zu_ende(w, 300000) && !w->letztes_ok);
        PRUEFE(w->gesendet == 0 && memcmp(w->c.flash, ALT, sizeof ALT) == 0);
    }
}

static void takt_und_lader(void)
{
    // Leerer Chip, Programm beschädigt, Programm gültig; der Takt geht um bis zu 4,5 % falsch
    static const int takte[] = {0, 10, -10, 20, -20, 30, -30, 37, -37, 40, -40, 45};
    for (size_t i = 0; i < sizeof takte / sizeof *takte; i++) {
        for (int fall = 0; fall < 3; fall++) {
            snprintf(wo, sizeof wo, "im Lader, Takt %+d Promille, Fall %d", takte[i], fall);
            welt_t *w = welt();
            w->c.takt = takte[i];
            if (fall == 0) memset(w->c.flash, 0xFF, sizeof w->c.flash);
            if (fall == 1) w->c.flash[700] ^= 1;
            if (fall == 2) w->c.merker = true;
            neustart(w, false);
            vor(w, 1000);
            PRUEFE(w->c.lage == LADER);
            vor(w, 20000);
            PRUEFE(nla_modus(w->l) == NLA_M_LADER);
            PRUEFE(!nla_aktiv(w->l) && w->c.beginn == 0 && w->c.info == 0);        // nur zuhören, nur anbieten
            PRUEFE(w->l->lader.zustand == (fall == 2 ? RR_LZ_GUELTIG : RR_LZ_LEER));
            PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok && laeuft_neu(w, &klein));
            PRUEFE(w->baud == 115200);
            sauber(w);
        }
        // Aus dem laufenden Programm: Im Programm stimmt der Takt, im Lader nicht
        snprintf(wo, sizeof wo, "aus dem Programm, Takt %+d Promille", takte[i]);
        welt_t *w = welt();
        w->c.takt = takte[i];
        vor(w, 3000);
        PRUEFE(los(w, &klein) == NULL && zu_ende(w, 120000) && w->letztes_ok && laeuft_neu(w, &klein));
        if (!w->letztes_ok) printf("       %s\n", w->letztes);
        PRUEFE(w->baud == 115200 && w->c.beginn == 1);
        sauber(w);
        // Der ESP startet neu, während der Chip im Lader steht: Er findet ihn und schreibt nicht von selbst
        snprintf(wo, sizeof wo, "ESP startet beim Schreiben neu, Takt %+d Promille", takte[i]);
        w = welt();
        w->c.takt = takte[i];
        vor(w, 3000);
        PRUEFE(los(w, &klein) == NULL);
        while (w->c.schreiben < 3 && nla_laeuft(w->l)) vor(w, 1);
        esp_neu(w);
        neuversuch(w, &klein);
    }
    // Auch das neue Programm geht falsch (Abgleich verloren): Es wird trotzdem gefunden, und n_regel kann mit ihm reden,
    // sonst käme der Abgleich nie hinein
    snprintf(wo, sizeof wo, "Programm verstimmt");
    welt_t *w = welt();
    vor(w, 3000);
    w->c.takt = 30;
    w->c.unkorrigiert = true;
    neuversuch(w, &klein);
    vor(w, 5000);
    PRUEFE(n_regel_verbunden(&w->r));
}

// Der CRC-Baustein im Chip rechnet anders als im Handbuch: Der Lader rechnet von Hand und braucht Sekunden
static void langsame_crc(void)
{
    for (int fall = 0; fall < 2; fall++) {
        snprintf(wo, sizeof wo, "langsame CRC, Fall %d", fall);
        welt_t *w = welt();
        w->c.langsam = true;
        vor(w, 3000);
        PRUEFE(los(w, &klein) == NULL && (!fall || zu_ende(w, 60000)));
        if (fall) {                               // aus dem Lader, die Antwort auf ABSCHLUSS bzw. START geht verloren
            PRUEFE(w->letztes_ok && w->c.beginn == 1 && w->baudwechsel == 0);
            for (int k = 1; k < 12; k++) {
                w->c.merker = true;
                neustart(w, false);
                w->erlaubt = false;
                vor(w, 5000);
                w->st = (stoerung_t){.art = ST_WEG, .richtung = 1, .bei = w->zum_esp.zahl + k, .zufall = 3};
                w->enden = 0;
                PRUEFE(los(w, k % 2 ? &klein : &gross) == NULL && zu_ende(w, 60000) && w->letztes_ok);
                if (!w->letztes_ok) printf("       k %d: %s\n", k, w->letztes);
            }
        }
        PRUEFE(zu_ende(w, 60000) && w->letztes_ok);
        sauber(w);
    }
}

// Im Chip steht ein gültiges Programm derselben Version, aber anderen Inhalts: Es wird überschrieben, nicht gestartet
static void gleiche_version(void)
{
    static uint8_t anders[1000];
    snprintf(wo, sizeof wo, "gleiche Version, anderer Inhalt");
    abbild(anders, sizeof anders, klein.version, 77);
    welt_t *w = welt();
    memcpy(w->c.flash, anders, sizeof anders);
    w->c.merker = true;
    neustart(w, false);
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok && laeuft_neu(w, &klein) && w->c.beginn == 1);
    // Unseres steht schon geprüft im Chip (ESP fiel kurz vor dem Start aus): nur noch starten
    w->c.merker = true;
    neustart(w, false);
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok && w->c.beginn == 1 && w->c.start == 2);
}

static void rettung(void)
{
    // Das Programm ist gültig, sagt aber nichts. Aus- und Einschalten bringt den Lader dazu, 5 s zuzuhören
    for (int versatz = 0; versatz < 140; versatz += 7) {
        snprintf(wo, sizeof wo, "Rettung, Versatz %d ms", versatz);
        welt_t *w = welt();
        w->c.stumm = true;
        vor(w, 5000 + versatz);
        PRUEFE(nla_modus(w->l) == NLA_M_UNBEKANNT && w->gesendet == 0);
        PRUEFE(los(w, &klein) == NULL);
        PRUEFE(nla_wartet(w->l) && strstr(nla_text(w->l), "10 Sekunden warten und wieder einschalten"));
        vor(w, 5000);
        PRUEFE(w->c.beginn == 0);
        strom(w, false);
        vor(w, 4000);
        strom(w, true);
        w->c.stumm = false;                       // das neue Programm spricht
        PRUEFE(zu_ende(w, 60000) && w->letztes_ok && laeuft_neu(w, &klein));
        PRUEFE(w->l->einstiege == 0);             // im Fenster gefangen, nicht über das laufende Programm
        sauber(w);
    }
    // In der Maschine geht der ESP mit aus. Er beginnt nach dem Start gleich wieder (den Wunsch merkt er sich, software_test.c)
    for (int start = 300; start <= 6000; start += 300) {
        snprintf(wo, sizeof wo, "Rettung, ESP sendet %d ms nach dem Einschalten", start);
        welt_t *w = welt();
        w->c.stumm = true;
        vor(w, 5000);
        PRUEFE(los(w, &klein) == NULL && nla_wartet(w->l));
        vor(w, 3000);
        strom(w, false);
        vor(w, 10000);
        strom(w, true);
        for (int i = 0; i < start; i++) {         // so lange startet er
            w->ms++;
            chip_takt(w);
        }
        esp_neu(w);
        PRUEFE(los(w, &klein) == NULL);
        if (start < 4900) {
            w->c.stumm = false;
            PRUEFE(zu_ende(w, 60000) && w->letztes_ok && laeuft_neu(w, &klein) && w->l->einstiege == 0);
        } else {                                  // zu spät: Er wartet weiter auf das nächste Einschalten
            vor(w, 20000);
            PRUEFE(nla_wartet(w->l) && w->c.beginn == 0 && w->c.lage == PROGRAMM);
        }
        sauber(w);
    }
    snprintf(wo, sizeof wo, "Rettung ohne Einschalten");
    welt_t *w = welt();
    w->c.stumm = true;
    vor(w, 5000);
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 200000) && !w->letztes_ok && w->c.beginn == 0);
    w->c.stumm = false;
    neuversuch(w, &klein);
}

static void strom_weg(void)
{
    // Jeder Flash-Vorgang: 60 Sektoren, 8 Blöcke zu 16 × 8 Byte, der Kopf beim Abschluss
    welt_t *w = welt();
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok);
    const int vorgaenge = w->c.vorgang;
    PRUEFE(vorgaenge == 60 + 8 * 16 + 1);
    for (int bei = 1; bei <= vorgaenge; bei++) {
        for (int esp = 0; esp < 2; esp++) {       // der ESP bekommt seinen Strom von der Maschine (1) oder von USB (0)
            snprintf(wo, sizeof wo, "Strom weg bei Vorgang %d, ESP %s", bei, esp ? "auch" : "läuft weiter");
            w = welt();
            vor(w, 3000);
            PRUEFE(los(w, &klein) == NULL);
            w->c.strom_weg_bei = bei;
            while (w->c.lage != AUS && nla_laeuft(w->l)) vor(w, 1);
            PRUEFE(w->c.lage == AUS);
            vor(w, 1500);
            if (esp) esp_neu(w);
            strom(w, true);
            if (!esp) {                           // er macht von selbst weiter, der Benutzer hatte zugestimmt
                PRUEFE(zu_ende(w, 60000) && w->letztes_ok && laeuft_neu(w, &klein));
                if (!w->letztes_ok) printf("       %s\n", w->letztes);
                sauber(w);
                continue;
            }
            vor(w, 5000);
            PRUEFE(w->c.lage == LADER && w->l->lader.zustand == RR_LZ_LEER && !nla_laeuft(w->l));
            neuversuch(w, &klein);
        }
    }
    printf("  Strom weg an jeder von %d Stellen, je mit und ohne Neustart des ESP\n", vorgaenge);
    snprintf(wo, sizeof wo, "Strom bleibt weg");
    w = welt();
    vor(w, 3000);
    w->c.strom_weg_bei = 100;
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 200000) && !w->letztes_ok && w->c.lage == AUS);
    PRUEFE(w->baud == 115200 && !nla_aktiv(w->l) && nla_fehler(w->l) != NULL);
    neuversuch(w, &klein);
}

static void gestoerte_rahmen(void)
{
    // Jeden Rahmen beider Richtungen einmal verlieren, doppeln, verfälschen: Es gelingt ohne neuen Befehl
    welt_t *w = welt();
    vor(w, 3000);
    const int ab[2] = {w->zum_chip.zahl, w->zum_esp.zahl};
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000));
    const int bis[2] = {w->zum_chip.zahl, w->zum_esp.zahl};
    int zahl = 0;
    for (int richtung = 0; richtung < 2; richtung++) {
        for (int bei = ab[richtung] + 1; bei <= bis[richtung]; bei++) {
            for (int art = ST_WEG; art <= ST_KAPUTT; art++, zahl++) {
                snprintf(wo, sizeof wo, "Rahmen %d %s, Art %d", bei, richtung ? "zum ESP" : "zum Chip", art);
                w = welt();
                w->st = (stoerung_t){.art = art, .richtung = richtung, .bei = bei, .zufall = (unsigned)(bei * 7 + art)};
                vor(w, 3000);
                PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok && laeuft_neu(w, &klein));
                if (!w->letztes_ok) printf("       %s\n", w->letztes);
                sauber(w);
            }
        }
    }
    printf("  %d einzelne Störungen\n", zahl);
    // Schlechte Leitung. Gelingt es nicht, dann mit klarem Fehler, und danach geht es wieder
    static const int anteile[] = {10, 50, 100, 300};
    for (size_t i = 0; i < 4; i++) {
        int gut = 0;
        for (unsigned saat = 1; saat <= 100; saat++) {
            snprintf(wo, sizeof wo, "%d Promille gestört, Saat %u", anteile[i], saat);
            w = welt();
            vor(w, 3000);
            w->st.promille = anteile[i];
            w->st.zufall = saat * 7919u;
            if (los(w, &klein) == NULL) {
                PRUEFE(zu_ende(w, 650000));
                gut += w->letztes_ok;
                PRUEFE(!w->letztes_ok || laeuft_neu(w, &klein));
            }
            sauber(w);
            if (!w->letztes_ok) neuversuch(w, &klein);
        }
        printf("  %d %% der Rahmen gestört: %d von 100 gelingen beim ersten Mal\n", anteile[i] / 10, gut);
        PRUEFE(anteile[i] > 100 || gut >= 99);
    }
}

static void abbruch(void)
{
    welt_t *w = welt();
    vor(w, 3000);
    PRUEFE(!nla_abbrechen(w->l));                 // es läuft nichts
    PRUEFE(los(w, &klein) == NULL);
    const int64_t t0 = w->ms;
    zu_ende(w, 60000);
    const int dauer = (int)(w->ms - t0);
    unsigned phasen = 0;
    for (int t = 0; t < dauer; t += 7) {
        snprintf(wo, sizeof wo, "Abbruch nach %d ms", t);
        w = welt();
        vor(w, 3000);
        PRUEFE(los(w, &klein) == NULL);
        vor(w, t);
        if (!nla_laeuft(w->l)) break;
        phasen |= 1u << w->l->phase;
        const int geschrieben = w->c.schreiben;
        const bool probe = w->l->phase == 10;     // P_PROBE: Meldet sich das neue Programm noch im selben Takt, ist es gelungen
        PRUEFE(nla_abbrechen(w->l));
        PRUEFE(zu_ende(w, 3500));
        if (probe && w->letztes_ok) {
            PRUEFE(laeuft_neu(w, &klein));
            continue;
        }
        PRUEFE(!w->letztes_ok && strcmp(w->letztes, "Abgebrochen") == 0);
        PRUEFE(nla_fehler(w->l) && strcmp(nla_fehler(w->l), "Abgebrochen") == 0 && w->l->schritt == NLA_FEHLER && w->enden == 1);
        PRUEFE(w->c.lage != LOESCHT);             // erst zu Ende löschen lassen, dann „Abgebrochen“ melden
        PRUEFE(w->c.schreiben <= geschrieben + 1);  // höchstens der Block, der schon unterwegs war
        vor(w, 20);                               // was noch auf der Leitung liegt
        neuversuch(w, &klein);
    }
    PRUEFE(phasen == 0x7EE);                      // jede Phase außer der Rettung war dabei
    printf("  Abbruch alle 7 ms über %d ms, Phasen 0x%x\n", dauer, phasen);
    snprintf(wo, sizeof wo, "Abbruch der Rettung");
    w = welt();
    w->c.stumm = true;
    vor(w, 5000);
    PRUEFE(los(w, &klein) == NULL);
    vor(w, 1000);
    PRUEFE(nla_abbrechen(w->l) && zu_ende(w, 100) && !nla_aktiv(w->l));
    const int gesendet = w->gesendet;
    PRUEFE(gesendet > 0);
    vor(w, 5000);
    PRUEFE(w->gesendet == gesendet);
}

static void esp_neustart(void)
{
    int zahl = 0;
    for (int t = 0; t < 4000; t += 23, zahl++) {
        snprintf(wo, sizeof wo, "ESP startet nach %d ms neu", t);
        welt_t *w = welt();
        vor(w, 3000);
        PRUEFE(los(w, &klein) == NULL);
        vor(w, t);
        esp_neu(w);
        w->erlaubt = true;                        // was noch auf der Leitung liegt
        vor(w, 20);
        neuversuch(w, &klein);
    }
    printf("  ESP-Neustart zu %d Zeitpunkten\n", zahl);
}

static void schlechtes_ende(void)
{
    snprintf(wo, sizeof wo, "Prüfsumme 0 im HALLO");
    welt_t *w = welt();
    vor(w, 3000);
    w->c.crc_null = true;
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && !w->letztes_ok && strstr(w->letztes, "00000000"));
    w->c.crc_null = false;
    neuversuch(w, &klein);

    snprintf(wo, sizeof wo, "falsche Version läuft");
    w = welt();
    vor(w, 3000);
    w->c.falsche_version = true;
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && !w->letztes_ok && strstr(w->letztes, "erwartet"));

    snprintf(wo, sizeof wo, "falsche Platine nach dem Start");
    w = welt();
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL);
    while (w->c.beginn < 1 && nla_laeuft(w->l)) vor(w, 1);
    w->c.geraet = RR_G_ERSATZPLATINE;
    PRUEFE(zu_ende(w, 60000) && !w->letztes_ok);

    snprintf(wo, sizeof wo, "neues Programm startet nicht");
    w = welt();
    vor(w, 3000);
    w->c.startet_nicht = true;
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && !w->letztes_ok && strstr(w->letztes, "startet nicht"));
    PRUEFE(w->c.beginn == 1 && w->c.start == 3);  // nicht noch einmal löschen, das Abbild war gut
    w->c.startet_nicht = false;
    neuversuch(w, &klein);

    snprintf(wo, sizeof wo, "neues Programm schweigt");
    w = welt();
    vor(w, 3000);
    PRUEFE(los(w, &klein) == NULL);
    while (w->c.schreiben < 1 && nla_laeuft(w->l)) vor(w, 1);
    w->c.stumm = true;
    PRUEFE(zu_ende(w, 60000) && !w->letztes_ok && strstr(w->letztes, "meldet sich nicht"));
    PRUEFE(w->baud == 115200);

    snprintf(wo, sizeof wo, "Flash einmal kaputt");
    w = welt();
    vor(w, 3000);
    w->c.flash_kaputt = 1;
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && w->letztes_ok && w->c.beginn == 2);
    snprintf(wo, sizeof wo, "Flash immer kaputt");
    w = welt();
    vor(w, 3000);
    w->c.flash_kaputt = 1000;
    PRUEFE(los(w, &klein) == NULL && zu_ende(w, 60000) && !w->letztes_ok && strstr(w->letztes, "Speicher"));
    PRUEFE(w->c.beginn == 4 && w->c.lage == LADER);
    w->c.flash_kaputt = 0;
    neuversuch(w, &klein);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    abbild(ALT, sizeof ALT, 0x0100, 1);
    klein = abbild(KLEIN, sizeof KLEIN, 0x0200, 2);
    gross = abbild(GROSS, sizeof GROSS, 0x0201, 3);
    abbild_pruefen_test();
    gerade();
    nur_im_standby();
    nicht_bei_heissem_fehler();
    falsche_platine();
    ohne_freigabe();
    takt_und_lader();
    langsame_crc();
    gleiche_version();
    rettung();
    schlechtes_ende();
    abbruch();
    esp_neustart();
    gestoerte_rahmen();
    strom_weg();
    printf("Lader: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler != 0;
}
