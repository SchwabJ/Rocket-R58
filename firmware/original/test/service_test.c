// Service, geordneter Neustart, Lader-Einstieg und ECO wie Rocket. Teil von or_test.c
#define AN(a) (((a) << 8) | 1)
#define HEIZT_K OR_A_SSR_KAFFEE
#define HEIZT_D OR_A_SSR_DAMPF

static void dienst(double tk0, double td0, double pegel)        // Einrichtung offen: genau dafür ist der Service da
{
    sim_neu(tk0, td0, pegel);
    sim_start(1);
    sim(2);
    (void)befehl(RR_B_SERVICE, 1);
}
static uint32_t dauer(uint8_t bit, double s)                    // ms, in denen der Ausgang in den nächsten s Sekunden an ist
{
    uint32_t n = 0;
    for (int i = 0; i < s * 100; i++) {
        sim_schritt();
        n += (S.aus & bit) ? 10 : 0;
    }
    return n;
}

// Alle mit demselben Schalter: Ohne die Sperren des Service müssen sie einzeln rot werden
static bool s_hebel(void)
{
    for (int a = RR_A_SSR_KAFFEE; a <= RR_A_SSR_DAMPF; a++) {
        uint8_t bit = a == RR_A_SSR_DAMPF ? HEIZT_D : HEIZT_K;
        dienst(20, 20, 1.4);
        if (befehl(RR_B_AUSGANG, AN(a)) != RR_OK || dauer(bit, 0.5) < 350) return false;
        S.m.hebel = true;
        if (dauer(bit, 1) > 60 || befehl(RR_B_AUSGANG, AN(a)) != RR_URSACHE_BESTEHT || or_zustand != RR_Z_SERVICE) return false;
    }
    dienst(20, 20, 0.2);
    sim(2);
    if (befehl(RR_B_AUSGANG, AN(RR_A_FUELLVENTIL)) != RR_OK || dauer(OR_A_EV_C, 1) < 500) return false;
    S.m.hebel = true;
    return dauer(OR_A_EV_C, 1) <= 60 && befehl(RR_B_AUSGANG, AN(RR_A_FUELLVENTIL)) == RR_URSACHE_BESTEHT;
}
static bool s_verbindung(void)
{
    dienst(20, 20, 1.4);
    if (befehl(RR_B_AUSGANG, AN(RR_A_PUMPE)) != RR_OK) return false;
    S.s3 = false;
    return dauer(OR_A_PUMPE, 3) <= 1300 && or_zustand == RR_Z_STANDBY;
}
static bool s_frist(void)
{
    static const uint8_t bit[6] = {OR_A_PUMPE, OR_A_EV_C, OR_A_EV_R, OR_A_EV_TAN, HEIZT_K, HEIZT_D};
    for (int a = 0; a < 6; a++) {
        sim_neu(20, 20, a == RR_A_FUELLVENTIL ? 0.2 : 1.4);
        ee_einst(RR_E_WASSERQUELLE, a == RR_A_TANKVENTIL);
        S.tank = RR_S_NASS;
        sim_start(1);
        sim(3);
        if (befehl(RR_B_SERVICE, 1) != RR_OK || befehl(RR_B_AUSGANG, AN(a)) != RR_OK) return false;
        uint32_t d = dauer(bit[a], 8), max = a < 4 ? 5000 : 2000;
        if (d > max || d < max - 300 || S.aus) return false;
    }
    return true;
}
static bool s_konto(void)                       // Dauernd erneuert: nie mehr als 10 s in 60 s, je Heizung
{
    dienst(20, 20, 1.4);
    static uint8_t an[2][20000];
    for (int i = 0; i < 20000; i++) {
        uint8_t nutz[8];
        if (i % 30 == 0) s3_senden(RR_BEFEHL, nutz, rr_pack_befehl(RR_B_AUSGANG, AN(i / 1100 % 2 ? RR_A_SSR_DAMPF : RR_A_SSR_KAFFEE), nutz));
        sim_schritt();
        an[0][i] = (S.aus & HEIZT_K) != 0;
        an[1][i] = (S.aus & HEIZT_D) != 0;
    }
    int summe[2] = {0, 0}, max = 0;
    for (int i = 0; i < 20000; i++)
        for (int k = 0; k < 2; k++) {
            summe[k] += an[k][i] - (i >= 6000 ? an[k][i - 6000] : 0);
            if (summe[k] > max) max = summe[k];
        }
    return max <= 1003 && max > 900 && !or_verriegelt;
}
static bool s_heiss(void)                       // Grenze 90 °C gilt für beide Fühler: Sie könnten vertauscht sein
{
    for (int k = 0; k < 2; k++)
        for (int a = RR_A_SSR_KAFFEE; a <= RR_A_SSR_DAMPF; a++) {
            dienst(k ? 60 : 91, k ? 91 : 60, 1.4);
            if (befehl(RR_B_AUSGANG, AN(a)) != RR_URSACHE_BESTEHT || dauer(HEIZT_K | HEIZT_D, 1)) return false;
        }
    return true;
}
static bool s_fuehler(void)
{
    dienst(20, 20, 1.4);
    if (befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE)) != RR_OK) return false;
    sim(0.2);
    S.m.ntc_offen[1] = true;
    return dauer(HEIZT_K, 0.45) <= 220;         // sofort, nicht erst mit F02 nach 0,5 s
}
static bool s_trocken(void)
{
    dienst(20, 20, 0.2);
    return befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE)) == RR_URSACHE_BESTEHT && befehl(RR_B_AUSGANG, AN(RR_A_SSR_DAMPF)) == RR_URSACHE_BESTEHT &&
           !dauer(HEIZT_K | HEIZT_D, 1);
}
static bool s_ruhe(void)
{
    dienst(20, 20, 1.4);
    sim(595);
    if (or_zustand != RR_Z_SERVICE) return false;
    sim(7);
    return or_zustand == RR_Z_STANDBY;
}
static bool s_ventil(void)
{
    dienst(20, 20, 1.4);                        // Festwasser
    return befehl(RR_B_AUSGANG, AN(RR_A_TANKVENTIL)) == RR_ABGELEHNT && befehl(RR_B_AUSGANG, AN(RR_A_FUELLVENTIL)) == RR_URSACHE_BESTEHT;
}

static double hub(int heizung, bool tausch, double t0, bool *fehler_da)   // K am Fühler dieses Kessels nach 10 s Heizen
{
    sim_neu(t0, t0, 1.4);
    S.tausch = tausch;
    sim_start(1);
    sim(4);
    int f = tausch ? !heizung : heizung;
    (void)befehl(RR_B_SERVICE, 1);
    int16_t vor = or_t[f], max = vor;
    for (int i = 0; i < 12000; i++) {
        if (i < 900 && i % 100 == 0) (void)befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE + heizung));
        sim_schritt();
        if (or_t[f] > max) max = or_t[f];
    }
    *fehler_da = or_verriegelt != 0;
    return (max - vor) / 100.0;
}

static void test_service(void)
{
    printf("Service: Ausgänge einzeln, Sperren, danach dieselben Läufe ohne Sperren\n");
    static bool (*const lauf[])(void) = {s_hebel, s_verbindung, s_frist, s_konto, s_heiss, s_fuehler, s_trocken, s_ruhe, s_ventil};
    for (size_t i = 0; i < sizeof(lauf) / sizeof(*lauf); i++) {
        or_test_aus = 0;
        bool an = lauf[i]();
        bool sauber = S.inv == 0;
        or_test_aus = 1u << OR_P_SERVICE;
        bool aus = lauf[i]();
        or_test_aus = 0;
        geprueft += 2;
        if (!an || !sauber || aus) {
            fehler++;
            printf("  FEHLER Service-Sperre %zu: %d, sauber %d (%s), Gegenprobe %d\n", i, an, sauber, S.inv_text ? S.inv_text : "-", aus);
        }
    }
    // Zustände und Grenzen
    dienst(20, 20, 1.4);
    PRUEF(or_zustand == RR_Z_SERVICE);
    sim(0.2);
    PRUEF((S.st.flags & RR_FL_SERVICE) && S.st.zustand == RR_Z_SERVICE);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_NEUSTART, 0), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_WERKSEINSTELLUNG, RR_WERK_MAGIE), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(einst(RR_E_KENNLINIE_BELEGT, 1), RR_FALSCHER_ZUSTAND);
    int quatsch[] = {AN(6), AN(7), AN(8), 0x0002, 0x10001, -1, AN(200), 0x7FFFFFFF};
    for (size_t i = 0; i < sizeof(quatsch) / sizeof(*quatsch); i++) PRUEF_GL(befehl(RR_B_AUSGANG, quatsch[i]), RR_ABGELEHNT);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_PUMPE)), RR_OK);
    sim(0.1);
    PRUEF_GL(S.aus, OR_A_PUMPE | OR_A_EV_R);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE)), RR_ABGELEHNT);     // immer nur einer
    PRUEF_GL(befehl(RR_B_AUSGANG, RR_A_SSR_KAFFEE << 8), RR_OK);           // „aus“ für einen anderen ändert nichts
    PRUEF(S.aus & OR_A_PUMPE);
    PRUEF_GL(befehl(RR_B_AUSGANG, RR_A_PUMPE << 8), RR_OK);
    sim(0.02);
    PRUEF_GL(S.aus, 0);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE)), RR_OK);
    sim(0.5);
    PRUEF_GL(S.aus, OR_A_SSR_KAFFEE);
    PRUEF_GL(befehl(RR_B_SERVICE, 0), RR_OK);
    sim(0.02);
    PRUEF(S.aus == 0 && or_zustand == RR_Z_STANDBY);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_PUMPE)), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_SERVICE, 0), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_SERVICE, 2), RR_GRENZE);
    // Fehler im Service: alles aus, Zustand FEHLER, kein Weg zurück ohne Quittieren
    PRUEF_GL(befehl(RR_B_SERVICE, 1), RR_OK);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_PUMPE)), RR_OK);
    or_fehler(RR_F_KEIN_ANSTIEG_KAFFEE, 0);
    sim(0.02);
    PRUEF(S.aus == 0 && or_zustand == RR_Z_FEHLER);
    PRUEF_GL(befehl(RR_B_SERVICE, 1), RR_FEHLER_AKTIV);
    SAUBER();
    // Pumpe mit Hebel oben: 5 s je Befehl. Danach startet nichts von selbst, auch nicht nach „Ein“, bis der Hebel unten war
    sim_neu(20, 20, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    sim_start(4);
    sim(2);
    PRUEF_GL(befehl(RR_B_SERVICE, 1), RR_OK);
    S.m.hebel = true;
    sim(1);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_PUMPE)), RR_OK);
    uint32_t lief = dauer(OR_A_PUMPE, 8);
    PRUEF(lief >= 4700 && lief <= 5000 && S.aus == 0 && !or_bezug);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_PUMPE)), RR_OK);
    sim(1);
    PRUEF_GL(befehl(RR_B_SERVICE, 0), RR_OK);
    PRUEF(dauer(OR_A_LASTEN, 3) == 0 && or_zustand == RR_Z_STANDBY);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(dauer(OR_A_PUMPE, 5) == 0 && or_betrieb() && !or_bezug);
    S.m.hebel = false;
    PRUEF(dauer(OR_A_PUMPE, 1) == 0);
    S.m.hebel = true;
    PRUEF(dauer(OR_A_PUMPE, 1) > 800 && or_bezug);
    S.m.hebel = false;
    SAUBER();
    // Aus dem Betrieb gibt es keinen Service
    warm();
    PRUEF(bis_bereit());
    PRUEF_GL(befehl(RR_B_SERVICE, 1), RR_FALSCHER_ZUSTAND);
    // Füllen: Marke zuerst im EEPROM, endet mit der Sonde, F12 gilt auch hier
    dienst(20, 20, 0.95);
    sim(2);
    PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_FUELLVENTIL)), RR_OK);
    for (int i = 0; i < 40 && or_zustand == RR_Z_SERVICE; i++) {
        sim(1);
        if (S.m.pegel > 1.0) break;
        (void)befehl(RR_B_AUSGANG, AN(RR_A_FUELLVENTIL));
    }
    sim(4);
    PRUEF(S.m.pegel > 1.0 && S.m.pegel < 1.2 && S.aus == 0 && or_zustand == RR_Z_SERVICE && ereignisse(RR_EV_FUELLEN) == 1);
    SAUBER();
    dienst(20, 20, 0.2);
    for (int i = 0; i < 400 && or_zustand == RR_Z_SERVICE; i++) {
        S.m.pegel = 0.2;                        // es kommt kein Wasser an, die Sonde bleibt trocken
        (void)befehl(RR_B_AUSGANG, AN(RR_A_FUELLVENTIL));
        sim(1);
    }
    PRUEF((or_verriegelt & (1u << RR_F_FUELLZEIT)) && or_zustand == RR_Z_FEHLER && S.aus == 0);
    // Die Grenze „10 s in 60 s“ überlebt jeden Neustart außer Netz-Ein, sonst ließe sie sich mit dem Befehl NEUSTART umgehen
    for (int h = 0; h < 2; h++)
        for (int u = 1; u <= 5; u++) {
            if (u == 3 || u == 5) continue;         // Watchdog, Unterspannung: F20 verriegelt, da gibt es keinen Service
            dienst(20, 20, 1.4);
            uint32_t an_ms = 0;
            for (int i = 0; i < 12; i++) {
                (void)befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE + h));
                an_ms += dauer(h ? OR_A_SSR_DAMPF : OR_A_SSR_KAFFEE, 1);
            }
            PRUEF(an_ms > 9000 && an_ms <= 10100);
            PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE + h)), RR_GRENZE);
            sim_start(u);
            sim(3);
            PRUEF_GL(befehl(RR_B_SERVICE, 1), RR_OK);
            PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE + h)), u == 1 ? RR_OK : RR_GRENZE);
            if (u == 1) continue;
            sim(40);
            PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE + h)), RR_GRENZE);
            sim(10);
            PRUEF_GL(befehl(RR_B_AUSGANG, AN(RR_A_SSR_KAFFEE + h)), RR_OK);
        }
    // Anstieg am Fühler nach 10 s Heizung, auch vertauscht: der Assistent braucht ihn, und kein Wächter darf dabei falsch anschlagen
    for (int t = 0; t < 2; t++)
        for (int h = 0; h < 2; h++) {
            bool f, g;
            double kalt20 = hub(h, t, 20, &f), warm70 = hub(h, t, 70, &g);
            printf("  Heizung %s, Fühler %s: +%.2f K ab 20 °C, +%.2f K ab 70 °C\n", h ? "Dampf" : "Kaffee", t ? "vertauscht" : "richtig",
                   kalt20, warm70);
            PRUEF(kalt20 > 1.0 && warm70 > 0.8 && !f && !g);
        }
    S.tausch = false;
}

static void test_ende(void)
{
    printf("Neustart und Lader: erst speichern und antworten, dann los\n");
    warm();
    sim_start(4);
    sim(2);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9150), RR_OK);
    long w = S.ee_schreib;
    PRUEF_GL(befehl(RR_B_NEUSTART, 0), RR_OK);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9100), RR_FALSCHER_ZUSTAND);
    PRUEF(!or_neustart_noetig());
    PRUEF(SIM_BIS(or_neustart_noetig() == 1, 3) && S.ee_schreib > w + 30);
    sim_start(4);
    PRUEF_GL(OR_W(SOLL_KAFFEE), 9150);
    S.ee_stumm = true;                          // EEPROM antwortet nie: nach 4 s trotzdem
    sim(2);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9200), RR_OK);
    PRUEF_GL(befehl(RR_B_NEUSTART, 0), RR_OK);
    sim(3.5);
    PRUEF(!or_neustart_noetig());
    sim(0.7);
    PRUEF(or_neustart_noetig() == 1);
    // Lader
    warm();
    PRUEF(bis_bereit());
    PRUEF_GL(befehl(RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE), RR_ABGELEHNT);  // kein Lader im Chip
    or_hd.lader = 1;
    PRUEF_GL(befehl(RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE), RR_FALSCHER_ZUSTAND);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    PRUEF_GL(befehl(RR_B_BOOTLOADER, 1), RR_ABGELEHNT);
    PRUEF_GL(befehl(RR_B_BOOTLOADER, RR_BOOTLOADER_MAGIE), RR_OK);
    PRUEF_GL(befehl(RR_B_NEUSTART, 0), RR_OK);                             // ändert nichts mehr am Ziel
    PRUEF(SIM_BIS(or_neustart_noetig(), 1) && or_neustart_noetig() == 2 && S.aus == 0);
    or_hd.lader = 0;
    SAUBER();
}

static void test_quittieren(void)
{
    printf("Fehler mit bleibender Ursache: melden, abschalten, Quittieren erst danach, dann Standby\n");
    static const uint8_t nr[] = {RR_F_NTC_KAFFEE, RR_F_NTC_DAMPF, RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_SONDE};
    for (size_t i = 0; i < sizeof(nr); i++) {
        uint8_t n = nr[i], k = !(n & 1);        // 1 Kaffee, 2 Dampf, 4 Kaffee, 5 Dampf
        if (n > 2) k = n == RR_F_UEBERTEMP_DAMPF;
        warm();
        PRUEF(bis_bereit());
        if (n <= 2) S.m.ntc_offen[k] = true;
        else if (n == RR_F_SONDE) S.sonde_zwang = RR_S_UNBEKANNT;
        else S.m.tw[k] = S.m.ts[k] = k ? 135 : 115;
        PRUEF(SIM_BIS(verriegelt(n), 14));
        sim(0.3);
        PRUEF(or_zustand == RR_Z_FEHLER && S.aus == 0 && (S.st.fehler_verriegelt & (1u << n)) && letztes(RR_EV_FEHLER)->a == n);
        PRUEF_GL(befehl(RR_B_QUITTIEREN, n), RR_URSACHE_BESTEHT);
        PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_URSACHE_BESTEHT);
        PRUEF_GL(befehl(RR_B_EIN, 0), RR_FEHLER_AKTIV);
        S.m.ntc_offen[k] = false;
        S.sonde_zwang = -1;
        if (n == 4 || n == 5) S.m.tw[k] = S.m.ts[k] = 90;
        sim(3);
        PRUEF(verriegelt(n) && S.aus == 0);     // geht nie von selbst weg
        PRUEF_GL(befehl(RR_B_QUITTIEREN, n), RR_OK);
        sim(0.3);
        PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0 && !or_verriegelt);
        PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
        SAUBER();
    }
}

static void hebel_hoch_runter(void)
{
    S.m.hebel = true;
    sim(1);
    S.m.hebel = false;
    sim(1);
}

static void test_eco(void)
{
    printf("ECO: Standby nach dem letzten Bezug oder der letzten Bedienung, der Hebel weckt nur daraus\n");
    sim_neu(20, 20, 1.4);
    sim_start(1);
    PRUEF_GL(OR_W(ECO_NACH_MIN), 90);
    warm();
    ee_einst(RR_E_ECO_AN, 1);
    ee_einst(RR_E_ECO_NACH_MIN, 5);
    PRUEF(bis_bereit());
    sim(200);
    hebel_hoch_runter();                        // ein Bezug beginnt die Frist von vorn, jede Bedienung auch
    sim(200);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);       // Bedienung am Display oder Wecken aus der App
    sim(295);
    PRUEF(or_betrieb());
    sim(10);
    PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0 && !or_verriegelt);
    S.m.hebel = true;
    sim(3);
    PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0);
    S.m.hebel = false;
    sim(1);
    PRUEF(or_betrieb() && !or_bezug && S.pumpe_ms < 3000);
    // Hängt der Hebel beim Abschalten oben, weckt erst ein ganzer Hub
    PRUEF(SIM_BIS(or_zustand == RR_Z_STANDBY, 400));
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);   // von Hand gewählt: der Hebel weckt nicht mehr
    hebel_hoch_runter();
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    sim(5);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    hebel_hoch_runter();
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(SIM_BIS(or_zustand == RR_Z_STANDBY, 400));
    PRUEF_GL(einst(RR_E_KENNLINIE_BELEGT, 0), RR_OK);                      // Freigabe weg: auch der Hebel weckt nicht
    hebel_hoch_runter();
    PRUEF(or_zustand == RR_Z_STANDBY && S.aus == 0);
    // ECO erst nach langer Zeit eingeschaltet: nicht unter den Fingern weg, die Frist zählt ab der Bedienung
    warm();
    ee_einst(RR_E_ECO_NACH_MIN, 5);
    PRUEF(bis_bereit());
    sim(400);
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF_GL(einst(RR_E_ECO_AN, 1), RR_OK);
    sim(295);
    PRUEF(or_betrieb());
    sim(8);
    PRUEF_GL(or_zustand, RR_Z_STANDBY);
    SAUBER();
}
