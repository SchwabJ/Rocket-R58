// Prüfungen des Roh-Modus (RR_ANZ_ROH, rr_protokoll.h „Roh-Modus“), eingebunden von or_test.c. Gegenüber ist ein einfaches T5: 64K Worte RAM,
// 0x82 und 0x83 mit Prüfsumme, Flash-Auftrag über VP 00AA, Neustart über VP 0004. Beide Leitungen laufen mit 115 Byte je 10 ms, davor
// liegen wie in der HAL Ringe mit 255 Byte.
#include "n_dgus.h"

static struct {
    uint16_t ram[0x10000];
    uint8_t flash[0x10000];                                // ein Block Schriftspeicher
    uint8_t rx[260], ring[256], zur[4096], esp[4096];
    int rx_n, ring_n, zur_n, esp_n;
    uint8_t log[60000];                                    // alles, was am Display ankommt
    long log_n, rahmen, falsch, neustarts;
    int traeg;                                             // so viele Takte bis zur Antwort
    int zur_warte, flash_warte, boot_warte;
    bool da, herz;
    int ant_ok, ant_nicht;                                 // Quittungen auf RR_ANZ_ROH seit dem letzten Löschen
} T;

static uint16_t t5_bauen(uint8_t *aus, const uint8_t *inhalt, int n)
{
    uint16_t c = dgus_crc16_modbus(inhalt, (size_t)n);
    aus[0] = 0x5A, aus[1] = 0xA5, aus[2] = (uint8_t)(n + 2);
    memmove(aus + 3, inhalt, (size_t)n);
    aus[3 + n] = (uint8_t)c;                               // wie am Gerät: niederes Byte zuerst (or_anzeige.c, abschicken)
    aus[4 + n] = (uint8_t)(c >> 8);
    return (uint16_t)(n + 5);
}
static int t5_schreiben(uint8_t *aus, uint16_t vp, const uint16_t *w, int n)
{
    uint8_t p[260] = {0x82, (uint8_t)(vp >> 8), (uint8_t)vp};
    for (int i = 0; i < n; i++) p[3 + 2 * i] = (uint8_t)(w[i] >> 8), p[4 + 2 * i] = (uint8_t)w[i];
    return t5_bauen(aus, p, 3 + 2 * n);
}
static int t5_lesen(uint8_t *aus, uint16_t vp, uint8_t n)
{
    uint8_t p[4] = {0x83, (uint8_t)(vp >> 8), (uint8_t)vp, n};
    return t5_bauen(aus, p, 4);
}

static void t5_rahmen(const uint8_t *f, int n)
{
    uint8_t p[260];
    uint16_t v = (uint16_t)(f[4] << 8 | f[5]), c = dgus_crc16_modbus(f + 3, (size_t)(n - 5));
    if (f[n - 2] != (uint8_t)c || f[n - 1] != (uint8_t)(c >> 8)) {
        T.falsch++;
        return;
    }
    T.rahmen++;
    if (f[3] == 0x82) {
        for (int i = 0; i < (n - 8) / 2; i++) T.ram[(uint16_t)(v + i)] = (uint16_t)(f[6 + 2 * i] << 8 | f[7 + 2 * i]);
        if (T.ram[0xAA] >> 8 == 0x5A) T.flash_warte = 30;  // 300 ms, dann ist das Freigabe-Byte gelöscht
        if (T.ram[4] == 0x55AA && T.ram[5] == 0x5AA5) T.boot_warte = 150;
        memcpy(p, "\x82OK", 3);
        n = 3;
    } else {
        memcpy(p, f + 3, 4);
        for (int i = 0; i < f[6]; i++) p[4 + 2 * i] = (uint8_t)(T.ram[(uint16_t)(v + i)] >> 8), p[5 + 2 * i] = (uint8_t)T.ram[(uint16_t)(v + i)];
        n = 4 + 2 * f[6];
    }
    if (!T.zur_n) T.zur_warte = T.traeg;
    T.zur_n += t5_bauen(T.zur + T.zur_n, p, n);
}
static void t5_byte(uint8_t b)
{
    if (T.log_n < (long)sizeof(T.log)) T.log[T.log_n] = b;
    T.log_n++;
    if ((T.rx_n == 0 && b != 0x5A) || (T.rx_n == 1 && b != 0xA5)) {
        T.rx_n = 0;
        return;
    }
    T.rx[T.rx_n++] = b;
    if (T.rx_n > 2 && T.rx_n == T.rx[2] + 3) {
        T.rx_n = 0;
        t5_rahmen(T.rx, T.rx[2] + 3);
    }
}

// Ein Takt an beiden Leitungen, in der Reihenfolge von hal_uart_takt()
static void roh_schritt(void)
{
    int n, k;
    int16_t b;
    if (T.boot_warte && !--T.boot_warte) {
        memset(T.ram, 0, sizeof(T.ram));
        T.rx_n = T.zur_n = 0;
        T.neustarts++;
    }
    if (T.flash_warte && !--T.flash_warte) {
        T.ram[0xAA] &= 0xFF;
        for (int i = 0; i < 0x4000; i++) T.flash[2 * i] = (uint8_t)(T.ram[0x8000 + i] >> 8), T.flash[2 * i + 1] = (uint8_t)T.ram[0x8000 + i];
    }
    if (T.zur_n && T.zur_warte && --T.zur_warte == 0) T.zur_warte = 0;
    if (T.zur_n && !T.zur_warte) {
        n = T.zur_n > 115 ? 115 : T.zur_n;
        for (int i = 0; i < n; i++) or_anz_empfang(T.zur[i]);
        memmove(T.zur, T.zur + n, (size_t)(T.zur_n -= n));
    }
    if (T.herz && S.jetzt % RR_HERZ_MS == 0) T.esp_n += (int)rr_rahmen_bauen(RR_HERZ, ++S.folge, NULL, 0, T.esp + T.esp_n);
    n = T.esp_n > 115 ? 115 : T.esp_n;
    for (int i = 0; i < n; i++) or_empfang(T.esp[i]);
    memmove(T.esp, T.esp + n, (size_t)(T.esp_n -= n));
    while (T.ring_n < 255 && (b = or_anz_senden()) >= 0) T.ring[T.ring_n++] = (uint8_t)b;
    k = T.ring_n > 115 ? 115 : T.ring_n;
    if (T.da && !T.boot_warte)
        for (int i = 0; i < k; i++) t5_byte(T.ring[i]);
    memmove(T.ring, T.ring + k, (size_t)(T.ring_n -= k));
}

static void roh_neu(double k, double d)
{
    sim_neu(k, d, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    memset(&T, 0, sizeof(T));
    T.da = T.herz = true;
    T.traeg = 1;
    T.ram[0x1001] = 1;                                     // läuft schon: Seite 0 hieße „neu gestartet“
    S.s3 = false;                                          // HERZ kommt über die Leitung, sonst fiele es mitten in einen Rahmen
    sim_anzeige = roh_schritt;
}
static void roh_ab(const uint8_t *p, int n) { T.esp_n += (int)rr_rahmen_bauen(RR_ANZ_ROH, ++S.folge, p, (size_t)n, T.esp + T.esp_n); }
static int roh(const uint8_t *p, int n)                    // eine Nachricht, liefert die Quittung, -1 = keine
{
    int a = S.ant_n;
    roh_ab(p, n);
    uint8_t f = S.folge;
    for (int i = 0; i < 8 && S.ant_n == a; i++) sim_schritt();
    return S.ant_n == a + 1 && S.ant.auf_typ == RR_ANZ_ROH && S.ant.auf_folge == f ? S.ant.ergebnis : -1;
}
static int roh_lies(uint16_t v) { uint8_t p[16]; return roh(p, t5_lesen(p, v, 1)); }
static int roh_aus(void) { return roh(NULL, 0); }
static bool roh_antwort(const uint8_t *p, int n, double s)   // genau diese Bytes kommen zurück
{
    return SIM_BIS(S.zurueck_n >= (size_t)n, s) && S.zurueck_n == (size_t)n && !memcmp(S.zurueck, p, (size_t)n);
}
static bool beschrieben(void) { return T.ram[0x0082] && T.ram[0x1100] == 2 && T.ram[0x1103] == 93 && T.ram[0x1010 + 7] == 1; }
static void in_standby(void)
{
    sim_start(1);
    sim(1.5);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    sim(1);
    PRUEF(or_zustand == RR_Z_STANDBY && or_anzeige_lebt);
    S.zurueck_n = 0;
}

static void roh_bytes(void)
{
    printf("Roh-Modus: Bytes 1:1, Quittung, Längen\n");
    uint8_t p[RR_NUTZ_MAX], soll[600];
    roh_neu(93, 122);
    in_standby();
    // Fremde Software 1.7 schwieg. Diese quittiert, und das Display bekommt genau diese Bytes und sonst nichts mehr
    PRUEF_GL(roh_lies(0x000F), RR_OK);
    PRUEF(OR_ROH_AN);
    sim(0.3);
    S.zurueck_n = 0;
    T.log_n = 0;
    int n = 0;
    for (int l = 1; l <= RR_ANZ_ROH_MAX; l += 41) {
        for (int i = 0; i < l; i++) p[i] = (uint8_t)(n * 7 + i), soll[n + i] = p[i];
        n += l;
        PRUEF_GL(roh(p, l), RR_OK);
    }
    sim(1);
    PRUEF(T.log_n == n && !memcmp(T.log, soll, (size_t)n));
    PRUEF_GL(S.zurueck_n, 0);
    // Zurück ebenso, alle 256 Werte, auch was kein Rahmen ist
    T.rx_n = 0;
    for (int i = 0; i < 160; i++) T.zur[i] = soll[i] = (uint8_t)(i * 37);
    T.zur_n = 160;
    T.zur_warte = 0;
    PRUEF(roh_antwort(soll, 160, 0.2));
    S.zurueck_n = 0;
    for (int i = 0; i < 256; i++) T.zur[i] = soll[i] = (uint8_t)(255 - i);
    T.zur_n = 100;
    PRUEF(roh_antwort(soll, 100, 0.2));
    // Zu lang: keine Quittung, nichts davon kommt an, der Modus bleibt
    T.log_n = 0;
    PRUEF_GL(roh(p, RR_ANZ_ROH_MAX + 1), -1);
    PRUEF_GL(roh(p, RR_NUTZ_MAX), -1);
    PRUEF(T.log_n == 0 && OR_ROH_AN);
    // Zerstörter Rahmen: ebenso
    roh_ab(p, 60);
    T.esp[T.esp_n - 10] ^= 1;
    int a = S.ant_n;
    sim(0.1);
    PRUEF(T.log_n == 0 && S.ant_n == a);
    // Zwei volle in einem Takt gehen, die dritte wird ganz abgelehnt und ist später willkommen
    for (int i = 0; i < 3; i++) memset(p, 0x10 + i, RR_ANZ_ROH_MAX), roh_ab(p, RR_ANZ_ROH_MAX);
    for (int i = 0; i < T.esp_n; i++) or_empfang(T.esp[i]);
    T.esp_n = 0;
    sim(0.1);
    PRUEF_GL(S.ant.ergebnis, RR_GRENZE);
    PRUEF(T.log_n == 2 * RR_ANZ_ROH_MAX && T.log[0] == 0x10 && T.log[2 * RR_ANZ_ROH_MAX - 1] == 0x11);
    PRUEF_GL(roh(p, RR_ANZ_ROH_MAX), RR_OK);
    PRUEF_GL(roh_aus(), RR_OK);
    PRUEF(!OR_ROH_AN);
    SAUBER();
}

static void roh_zustaende(void)
{
    printf("Roh-Modus: nur in Standby und Fehler, danach ist alles wieder da\n");
    roh_neu(93, 122);
    PRUEF_GL((sim_start(1), sim(0.2), roh_lies(0x0F)), RR_FALSCHER_ZUSTAND);   // Start
    sim(2);
    PRUEF(or_betrieb());
    T.log_n = 0;
    PRUEF_GL(roh_lies(0x0F), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(roh_aus(), RR_FALSCHER_ZUSTAND);
    S.m.hebel = true;
    sim(1);
    PRUEF_GL(or_zustand, RR_Z_BEZUG);
    PRUEF_GL(roh_lies(0x0F), RR_FALSCHER_ZUSTAND);
    S.m.hebel = false;
    sim(1);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF_GL(befehl(RR_B_SERVICE, 1), RR_OK);
    PRUEF_GL(roh_lies(0x0F), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_SERVICE, 0), RR_OK);
    PRUEF(!OR_ROH_AN && or_zustand == RR_Z_STANDBY);
    PRUEF_GL(S.zurueck_n, 0);
    sim(1);
    // Rein, raus: Das Display wird ganz neu beschrieben, der ESP schreibt seine Werte neu
    PRUEF_GL(roh_lies(0x0F), RR_OK);
    memset(T.ram, 0xEE, sizeof(T.ram));
    T.ram[0x1000] = 11;                                    // „Ein“, während des Updates berührt
    S.anz_n = 0;
    sim(3);
    PRUEF(OR_ROH_AN && T.ram[0x1100] == 0xEEEE && S.anz_n == 0);
    uint16_t w = 0x0101;
    uint8_t p[16];
    PRUEF_GL(anz_schreiben(0x3000, &w, 1), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(roh_aus(), RR_OK);
    sim(0.5);
    PRUEF(!OR_ROH_AN && beschrieben() && T.ram[0x1001] == 1 && T.ram[0x84] == 0x5A01 && T.ram[0x85] == 1);
    PRUEF(or_zustand == RR_Z_STANDBY && T.ram[0x1000] == 0);   // die alte Taste zählt nicht
    PRUEF(anz_zaehlen(RR_ANZ_DA, -1, 0) == 1 && anz_zaehlen(RR_ANZ_WEG, -1, -1) == 0);
    PRUEF_GL(anz_schreiben(0x3000, &w, 1), RR_OK);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    sim(1);
    PRUEF(or_betrieb() && T.ram[0x1001] == 2);
    // Fehler: geht, außer die Seite „Netzstecker ziehen“ stünde an
    or_fehler(RR_F_KEIN_ANSTIEG_KAFFEE, 0);
    sim(0.5);
    PRUEF_GL(roh_lies(0x0F), RR_OK);
    or_fehler(RR_F_SSR_KLEBT_DAMPF, 0);                    // mitten im Update: „Netzstecker ziehen“ geht vor, ohne auf den ESP zu warten
    sim(0.5);
    PRUEF(!OR_ROH_AN);
    PRUEF_GL(T.ram[0x1001], 60 + RR_F_SSR_KLEBT_DAMPF);
    PRUEF_GL(roh_lies(0x0F), RR_FEHLER_AKTIV);
    sim(0.5);
    PRUEF_GL(T.ram[0x1001], 60 + RR_F_SSR_KLEBT_DAMPF);
    static const uint8_t heiss[] = {RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF};
    for (int i = 0; i < 4; i++) {
        roh_neu(93, 122);
        in_standby();
        or_fehler(heiss[i], 0);
        PRUEF_GL(roh(p, t5_lesen(p, 0x0F, 1)), RR_FEHLER_AKTIV);
        PRUEF(!OR_ROH_AN);
    }
    SAUBER();
}

static bool w_roh(void)                                    // keine Bedienung, keine Last. Mit Gegenprobe
{
    bool ok = true;
    roh_neu(93, 122);
    in_standby();
    if (roh_lies(0x0F) != RR_OK) ok = false;
    static const uint8_t b[] = {RR_B_EIN, RR_B_SERVICE, RR_B_ECO, RR_B_STANDBY, RR_B_QUITTIEREN, RR_B_ANZEIGE_SEITE, RR_B_WERKSEINSTELLUNG};
    for (size_t i = 0; i < sizeof(b); i++) {
        ok &= befehl(b[i], b[i] == RR_B_WERKSEINSTELLUNG ? RR_WERK_MAGIE : 1) == RR_FALSCHER_ZUSTAND;
        ok &= roh_lies(0x0F) == RR_OK && or_zustand == RR_Z_STANDBY && S.aus == 0;
    }
    // Zweite Sicherung: Stünde der Zustand trotzdem auf Betrieb, bliebe alles aus
    or_zustand = RR_Z_AUFHEIZEN;
    S.m.tw[0] = S.m.ts[0] = 60;
    for (int i = 0; i < 300; i++) sim_schritt(), ok &= S.aus == 0;
    sim_anzeige = NULL;
    return ok && !S.inv;
}

static void roh_sperren(void)
{
    printf("Roh-Modus: Hebel weckt nicht, auch nicht nachträglich\n");
    roh_neu(93, 122);
    ee_einst(RR_E_ECO_AN, 1);
    ee_einst(RR_E_ECO_NACH_MIN, 5);
    sim_start(1);
    PRUEF(SIM_BIS(or_zustand == RR_Z_STANDBY, 400));       // ECO hat sie weggeschickt, der Hebel würde wecken
    for (int i = 0; i < 2; i++) {
        PRUEF_GL(roh_lies(0x0F), RR_OK);
        S.m.hebel = !i;                                    // erst hoch, dann im zweiten Durchgang schon oben gewesen
        sim(0.5);
        S.m.hebel = false;
        sim(0.5);
        PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0);
        PRUEF_GL(roh_aus(), RR_OK);
        sim(3);
        PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0);
    }
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    SAUBER();
}

// Neustart oder Lader mitten aus dem Modus, das Display hat vorher viel geredet: so schnell fertig wie aus dem Standby
static double roh_neustart(int roh_byte, uint8_t b, int32_t arg)
{
    roh_neu(93, 122);
    in_standby();
    or_hd.lader = 1;
    if (roh_byte) {
        PRUEF_GL(roh_lies(0x0F), RR_OK);
        sim(0.2);
        for (int i = 0; i < roh_byte; i++) T.zur[i] = (uint8_t)i;
        T.zur_n = roh_byte;
        T.zur_warte = 0;
        sim(0.3);
    }
    uint32_t t = S.jetzt;
    PRUEF_GL(befehl(b, arg), RR_OK);
    PRUEF(SIM_BIS(or_neustart_noetig(), 5));
    or_hd.lader = 0;
    return (S.jetzt - t) / 1000.0;
}

static void roh_ende_von_selbst(void)
{
    static const int32_t raus[2][2] = {{RR_B_NEUSTART, 0}, {RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE}};
    for (int k = 0; k < 2; k++) {
        const double ohne = roh_neustart(0, (uint8_t)raus[k][0], raus[k][1]);
        for (int n = 7; n < 256; n += 31) {
            const double mit = roh_neustart(n, (uint8_t)raus[k][0], raus[k][1]);
            if (mit > ohne + 0.5) printf("  Befehl %d nach %d Byte: %.2f s statt %.2f s\n", (int)raus[k][0], n, mit, ohne);
            PRUEF(mit <= ohne + 0.5);
        }
    }
    printf("Roh-Modus: endet nach Stille, ohne Display kein Fehler\n");
    roh_neu(93, 122);
    in_standby();
    for (int i = 0; i < 12; i++) {                         // hält, solange Rohbytes kommen
        PRUEF_GL(roh_lies(0x0F), RR_OK);
        sim(2.9);
        PRUEF(OR_ROH_AN);
    }
    PRUEF_GL(roh_lies(0x0F), RR_OK);
    memset(T.ram + 0x1010, 0, 2 * 0x100);
    uint32_t t = S.jetzt;
    PRUEF(SIM_BIS(!OR_ROH_AN, 10));                        // HERZ, Befehle und Lesen halten ihn nicht
    printf("  ohne Rohbytes zu Ende nach %.2f s\n", (S.jetzt - t) / 1000.0);
    PRUEF(S.jetzt - t >= 3900 && S.jetzt - t <= RR_ANZ_ROH_S * 1000 + 100);
    PRUEF(SIM_BIS(beschrieben(), 1));
    // Display verstummt, noch bevor und während es neu bespielt wird: nichts zählt, nichts verriegelt
    PRUEF_GL(roh_lies(0x0F), RR_OK);
    T.da = false;
    for (int i = 0; i < 30; i++) {
        PRUEF_GL(roh_lies(0x0F), RR_OK);
        sim(2);
    }
    PRUEF(or_anzeige_weg == 0 && !or_verriegelt && !or_aktiv);
    PRUEF_GL(roh_aus(), RR_OK);
    sim(5);
    PRUEF(or_anzeige_weg == 0 && !or_anzeige_lebt);
    PRUEF_GL(roh_lies(0x0F), RR_OK);                       // ein Display, das nicht antwortet, lässt sich trotzdem bespielen
    T.da = true;
    memset(T.ram, 0, sizeof(T.ram));
    PRUEF_GL(roh_aus(), RR_OK);
    PRUEF(SIM_BIS(or_anzeige_lebt && beschrieben(), 3));
    // Neustart und Lader kommen durch, ein verlangter Neustart lässt sich nicht aufhalten
    PRUEF_GL(roh_lies(0x0F), RR_OK);
    PRUEF_GL(befehl(RR_B_NEUSTART, 0), RR_OK);
    PRUEF_GL(roh_lies(0x0F), RR_FALSCHER_ZUSTAND);
    PRUEF(SIM_BIS(or_neustart_noetig() == 1, 4.1));
    sim_start(4);
    sim(2);
    PRUEF(!OR_ROH_AN);
    or_hd.lader = 1;
    PRUEF_GL(roh_lies(0x0F), RR_OK);
    PRUEF_GL(befehl(RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE), RR_OK);
    PRUEF(SIM_BIS(or_neustart_noetig() == 2, 4.1));
    or_hd.lader = 0;
    SAUBER();
}

// So geht der ESP vor: 32 KB ins RAM ab 8000, dann der Auftrag über VP 00AA, warten, bis das Freigabe-Byte weg ist, zurücklesen
static double roh_block(int fenster, int traeg)
{
    static uint8_t bild[0x8000];
    enum { W = 58 };                                       // Worte je Rahmen: 8 + 2 × 58 = RR_ANZ_ROH_MAX
    uint8_t p[RR_ANZ_ROH_MAX];
    uint16_t w[W];
    roh_neu(93, 122);
    in_standby();
    T.traeg = traeg;
    for (size_t i = 0; i < sizeof(bild); i++) bild[i] = (uint8_t)rand();
    PRUEF_GL(roh_lies(0x0F), RR_OK);
    sim(0.2);
    S.zurueck_n = 0;
    T.rahmen = 0;
    long geschickt = 0;
    uint32_t t = S.jetzt;
    for (int ab = 0; ab < 0x4000 || S.zurueck_n < (size_t)geschickt * 8;) {
        while (ab < 0x4000 && geschickt - (long)S.zurueck_n / 8 < fenster) {
            int n = 0x4000 - ab < W ? 0x4000 - ab : W;
            for (int i = 0; i < n; i++) w[i] = (uint16_t)(bild[2 * (ab + i)] << 8 | bild[2 * (ab + i) + 1]);
            roh_ab(p, t5_schreiben(p, (uint16_t)(0x8000 + ab), w, n));
            ab += n;
            geschickt++;
        }
        sim_schritt();
        if (S.jetzt - t > 60000) break;
    }
    double kb = 32.0 / ((S.jetzt - t) / 1000.0);
    PRUEF_GL(T.rahmen, geschickt);
    PRUEF_GL(T.falsch, 0);
    const uint16_t auftrag[6] = {0x5A02, 0x0100, 0x8000, 0x0001, 0, 0};
    PRUEF_GL(roh(p, t5_schreiben(p, 0xAA, auftrag, 6)), RR_OK);
    bool fertig = false;
    for (int i = 0; i < 50 && !fertig; i++) {
        sim(0.05);
        S.zurueck_n = 0;
        PRUEF_GL(roh_lies(0xAA), RR_OK);
        PRUEF(SIM_BIS(S.zurueck_n >= 11, 0.2));
        fertig = S.zurueck[3] == 0x83 && S.zurueck[7] == 0;
    }
    PRUEF(fertig && !memcmp(T.flash, bild, sizeof(bild)));
    // Neustart des Displays, dann Ende: Der Kern findet es von selbst wieder
    const uint16_t neu[2] = {0x55AA, 0x5AA5};
    PRUEF_GL(roh(p, t5_schreiben(p, 0x04, neu, 2)), RR_OK);
    sim(0.05);
    PRUEF_GL(roh_aus(), RR_OK);
    PRUEF(SIM_BIS(or_anzeige_lebt && beschrieben(), 5));
    PRUEF(T.neustarts == 1 && !or_verriegelt);
    SAUBER();
    return kb;
}
static void roh_tempo(void)
{
    printf("Roh-Modus: 32 KB ins RAM, Auftrag, Rücklesen\n");
    for (int f = 1; f <= 6; f++) {
        double a = roh_block(f, 1), b = roh_block(f, 3);
        printf("  %d Rahmen unterwegs: %.1f KB/s, mit 20 ms trägerem Display %.1f KB/s\n", f, a, b);
        PRUEF(a > (f == 1 ? 2 : 4));
    }
}

// Zufall: Rohbytes, Befehle, Müll vom Display. Nie eine Last, nie ein falscher Rahmen, und am Ende arbeitet alles
static void roh_zufall(void)
{
    printf("Roh-Modus: Zufall\n");
    roh_neu(93, 122);
    in_standby();
    for (int i = 0; i < 60000; i++) {
        uint8_t p[RR_NUTZ_MAX];
        if (rand() % 6 == 0 && T.esp_n < 1000) {
            int n = rand() % 8 ? rand() % (RR_ANZ_ROH_MAX + 1) : rand() % 3;
            for (int k = 0; k < n; k++) p[k] = (uint8_t)rand();
            roh_ab(p, n);
            if (rand() % 50 == 0) T.esp[rand() % T.esp_n] ^= (uint8_t)(1 << rand() % 8);
        }
        if (rand() % 30 == 0) T.esp_n += (int)rr_rahmen_bauen(RR_BEFEHL, ++S.folge, p, rr_pack_befehl((uint8_t)(rand() % 4 ? 1 + rand() % 21 : RR_B_STANDBY), rand() % 3, p), T.esp + T.esp_n);
        if (rand() % 8 == 0)
            for (int n = rand() % 200; n > 0 && T.zur_n < 1000; n--) T.zur[T.zur_n++] = (uint8_t)(rand() % 4 ? rand() : 0x5A);
        if (rand() % 100 == 0) S.m.hebel = !S.m.hebel;
        if (S.zurueck_n > sizeof(S.zurueck) - 1000) S.zurueck_n = 0;
        or_hd.lader = 0;
        sim_schritt();
        if (or_neustart_noetig()) sim_start(4);
    }
    PRUEF(!S.inv && !S.wd_fehlt && !S.rahmen_falsch);
    S.m.hebel = false;
    T.esp_n = T.zur_n = 0;
    or_empfang(0);
    sim(6);
    PRUEF(!OR_ROH_AN && or_anzeige_lebt);
    PRUEF_GL(befehl(RR_B_STANDBY, 0) == RR_OK || or_verriegelt, 1);
}

static void test_roh(void)
{
    roh_bytes();
    roh_zustaende();
    roh_sperren();
    roh_ende_von_selbst();
    roh_tempo();
    roh_zufall();
    sim_anzeige = NULL;
}
