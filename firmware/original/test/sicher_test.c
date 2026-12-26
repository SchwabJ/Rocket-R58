// Fehlerfälle, von or_test.c eingebunden. w_*: mit Gegenprobe in der Tabelle.

// Die Grenzen gelten für das Modell. Mit doppelter Leistung bringt dieselbe Heizdauer mehr: bis 24 K (Dampf) und 13 K (Kaffee) darüber.
// Den Dampfkessel hält dann vorher sein Sicherheitsventil bei 1,8 bar, das sind 131 °C
static double grenze_l(int i, double g) { return g + (sim_leistung - 1) * (i ? 24 : 13); }

// Fühler löst sich im Betrieb und geht mit tau Sekunden auf t. Kessel höchstens bei grenze, danach F06/F07
static bool lose(int i, int32_t soll, double tau, double t, double grenze, double frist)
{
    warm();
    if (i) ee_einst(RR_E_SOLL_DAMPF, soll);
    else ee_einst(RR_E_SOLL_KAFFEE, soll);
    S.m.tw[i] = S.m.ts[i] = soll / 100.0;
    if (!bis_bereit()) return false;
    sim(60);
    S.lose_tau[i] = tau;
    S.lose_t[i] = t;
    uint32_t t0 = S.jetzt;
    bool ok = SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE + i), frist);
    if (ok && !or_test_aus2) printf("  Fühler %s lose (Soll %d, %3.0f s auf %3.0f °C): F%02d nach %3.0f s, Kessel höchstens %.1f °C\n", i ? "Dampf " : "Kaffee",
                                    soll / 100, tau, t, 6 + i, (S.jetzt - t0) / 1000.0, S.m.tmax[i]);
    return ok && S.m.tmax[i] < grenze_l(i, grenze);
}
static bool w_lose_k(void)
{
    // 93 °C: unter der festen Grenze von 105 °C. Bei 98 °C sind es höchstens 112 °C, das ist die Grenze der Ersatzplatine (RK_TMAX_KAFFEE_C), auch bei 100 °C
    return lose(0, 9300, 60, 30, 105, 60) && lose(0, 9300, 300, 45, 105, 60) && lose(0, 9800, 300, 45, 112, 60) &&
           lose(0, 10000, 300, 45, 112, 60);
}
static bool w_lose_d(void)
{
    return lose(1, 12200, 60, 30, 132, 200) && lose(1, 12200, 300, 45, 132, 300) && lose(1, 12600, 300, 45, 133.5, 300) &&
           lose(1, 12200, 60, 100, 135, 400) && lose(1, 12600, 60, 100, 135, 400);          // bleibt bei 100 °C stehen, sieht aus wie ein offener Dampfhahn
}

// Fühlerwert bleibt knapp unter (oder auf) dem Soll stehen: Der Regler sieht nur eine kleine Abweichung und heizt langsam immer mehr.
// pause > 0: dazu alle so viel Sekunden ein Bezug von steht_bezug Sekunden
static double steht_bezug = 25;
static bool steht_still;
static bool steht(int i, int soll, double t, double tau, double grenze, double frist, double pause)
{
    warm();
    ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
    ee_einst(i ? RR_E_SOLL_DAMPF : RR_E_SOLL_KAFFEE, soll * 100);
    S.m.tw[i] = S.m.ts[i] = soll;
    if (!bis_bereit()) return false;
    sim(120);
    S.lose_tau[i] = tau;
    S.lose_t[i] = t;
    uint32_t t0 = S.jetzt;
    while (!alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE + i) && (S.jetzt - t0) / 1000.0 < frist) {
        S.m.hebel = pause > 0 && fmod((S.jetzt - t0) / 1000.0, pause + steht_bezug) < steht_bezug;
        sim_schritt();
    }
    // Friert er genau auf dem Soll oder ein Hundertstel darunter ein, heizt der Regler gar nicht oder mit 1 bis 2 %: kein Fehler, aber
    // auch keine Gefahr: Der Kessel kühlt aus. Mit Auto-Standby kommt danach F11, weil der Fühler nicht mitfällt. Die Höchsttemperatur gilt trotzdem
    const bool aus = !or_verriegelt && !or_ausgesetzt[i] && or_stell[i] < 3 && S.m.tw[i] < soll + 0.2;
    const bool ok = alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE + i) || aus;
    S.m.hebel = false;
    sim(60);                                               // die Heizung läuft nach
    if (!or_test_aus2 && !steht_still) printf("  Fühler %s (Soll %d) steht bei %5.1f °C (%3.0f s)%s: %s nach %4.0f s, Kessel höchstens %.1f °C\n", i ? "Dampf " : "Kaffee", soll, t, tau,
                              pause > 0 ? ", mit Bezügen" : "", aus ? "Heizung aus" : ok ? (i ? "F07" : "F06") : "KEIN FEHLER", (S.jetzt - t0) / 1000.0 - 60, S.m.tmax[i]);
    return ok && S.m.tmax[i] < grenze_l(i, grenze);
}
static bool w_steht_k(void)
{
    static const double t[] = {85, 88, 90, 91, 92, 92.5, 92.9, 92.95, 92.98, 92.99};
    bool ok = true;
    for (int tau = 60; tau <= 300; tau += 240)
        for (size_t k = 0; k < sizeof(t) / sizeof(t[0]); k++) ok &= steht(0, 93, t[k], tau, 119, t[k] > 92.96 ? 10800 : 3600, 0);   // so knapp: 1 bis 2 % Leistung, die zählen nicht
    ok &= steht(0, 93, 91, 60, 119, 1800, 185);
    ok &= steht(0, 93, 92, 60, 119, 1800, 185);
    ok &= steht(0, 98, 95, 300, 126, 1800, 0);
    ok &= steht(0, 98, 97.5, 60, 126, 1800, 0);
    ok &= steht(0, 100, 97, 300, 126, 1800, 0);           // dieselben Grenzen wie bei 98 °C
    ok &= steht(0, 100, 99.5, 60, 126, 1800, 0);
    return ok;
}
static bool w_steht_d(void)
{
    static const double t[] = {100, 110, 117, 120, 121, 121.5, 121.9, 121.95, 121.98, 121.99};
    bool ok = true;
    for (int tau = 60; tau <= 300; tau += 240)
        for (size_t k = 0; k < sizeof(t) / sizeof(t[0]); k++) ok &= steht(1, 122, t[k], tau, 140, t[k] > 121.96 ? 14400 : 7500, 0);   // 0,01 K unter dem Soll heizt der Regler kaum noch, der Kessel kühlt aus
    ok &= steht(1, 126, 121, 300, 143, 1800, 0);
    ok &= steht(1, 126, 125.5, 60, 143, 1800, 0);
    return ok;
}

// Bezüge in kurzer Folge: Der Fühler steht oder löst sich, und kein Bezug löscht den Beweis
static bool folge(int i, double t, double tau, double grenze)
{
    double hoch = 0;
    bool ok = true;
    const int still = or_test_aus2 != 0;
    for (int b = 15; b <= 35; b += 10)
        for (int p = 10; p <= 110; p += p < 40 ? 10 : 35) {
            fflush(stdout);
            steht_bezug = b;
            steht_still = true;
            const bool gut = steht(i, i ? 122 : 93, t, tau, grenze, 1800, p);
            if (!gut && !still) printf("  Bezug %d s, Pause %d s, Fühler %s auf %.0f °C (%.0f s): %.1f °C, verriegelt %08X\n", b, p, i ? "Dampf" : "Kaffee", t, tau, S.m.tmax[i], (unsigned)or_verriegelt);
            ok &= gut;
            hoch = fmax(hoch, S.m.tmax[i]);
            if (!ok && still) break;
        }
    steht_bezug = 25;
    steht_still = false;
    if (!still) printf("  Fühler %s auf %.0f °C (%.0f s), Bezüge 15 bis 35 s, Pausen 10 bis 110 s: Kessel höchstens %.1f °C\n", i ? "Dampf " : "Kaffee", t, tau, hoch);
    return ok;
}
static bool w_folge_k(void) { return folge(0, 90, 1, 119) && folge(0, 92, 60, 119) && folge(0, 30, 60, 119); }
static bool w_folge_d(void) { return folge(1, 119, 1, 140) && folge(1, 121, 60, 140) && folge(1, 30, 60, 140); }

// Heizung und Fühler heil, die Wärme kommt nur spät an: anfangs kein Strom am Heizstab, oder alles ist träge
static bool spaet(double ohne_strom, double heiz, double fuehler)
{
    kalt(1.4);
    S.m.tau_heiz = heiz;
    S.m.tau_fuehler = fuehler;
    S.m.heizung_defekt[0] = S.m.heizung_defekt[1] = ohne_strom > 0;
    sim_start(1);
    sim(ohne_strom);
    S.m.heizung_defekt[0] = S.m.heizung_defekt[1] = false;
    const bool ok = SIM_BIS(or_zustand == RR_Z_BEREIT, 3600) && !or_verriegelt;
    if (!ok) printf("  Wärme spät (%.0f s ohne Strom, %.0f + %.0f s träge): F%08X bei %.1f °C\n", ohne_strom, heiz, fuehler, (unsigned)or_verriegelt, tk());
    return ok;
}
// Ein Bezug, auch ein langer: Die Heizung setzt nie aus
static void test_bezug_heizt(void)
{
    for (int s = 15; s <= 45; s += 10) {
        warm();
        PRUEF(bis_bereit());
        sim(120);
        PRUEF(SIM_BIS(!or_ausgesetzt[0], 120));    // eine Kontrollpause von vorher endet erst mit dem kalten Wasser
        S.m.hebel = true;
        int aus = 0;
        for (int k = 0; k < 120; k++) {
            if (k == s) S.m.hebel = false;
            sim(1);
            aus += or_ausgesetzt[0] != 0;
        }
        if (aus) printf("  Bezug %d s: Kaffeeheizung %d s ausgesetzt\n", s, aus);
        PRUEF(!aus && !or_verriegelt);
    }
}
static void test_spaet(void)
{
    printf("Kein Fehlalarm: Wärme kommt spät an\n");
    for (int s = 0; s <= 45; s += 15) PRUEF(spaet(s, 8, 4));
    for (int k = 1; k <= 4; k++) PRUEF(spaet(0, 8 + 4 * k, 4 + 2 * k));
}

// Fühler in Ordnung: nie ein Fehler, und beim Halten nur selten eine Kontrollpause, auch wenn der Kessel zwei- oder dreimal so viel verliert wie im Modell
// Pumpenschonung lässt sich nicht wegstellen: Höchstens zwei Drittel des Fensters, was auch immer eingestellt ist
static void test_pumpe_grenze(void)
{
    static const int16_t w[][3] = {{900, 120, 80}, {900, 360, 240}, {300, 300, 200}, {60, 360, 60}, {900, 1800, 900}};
    for (int i = 0; i < 5; i++) {
        warm();
        ee_einst(RR_E_PUMPE_MAX_LAUF_S, w[i][0]);
        ee_einst(RR_E_PUMPE_FENSTER_S, w[i][1]);
        ee_einst(RR_E_BEZUG_MAX_S, 30);
        PRUEF(bis_bereit());
        // Dauernd beziehen, mit den kürzesten Pausen: Irgendwann sperrt das Konto
        int hoch = 0;
        bool pause = false;
        for (int s = 0; s < 4000 && !pause; s++) {
            S.m.hebel = s % 31 != 30;
            sim(1);
            pause = S.st.fehler_aktiv & (1u << RR_F_PUMPE_PAUSE) && or_pumpe_pause;
            if (or_pumpe_s() > hoch) hoch = or_pumpe_s();
        }
        if (!pause || abs(hoch - w[i][2]) > 2) printf("  Höchstlauf %d s im Fenster %d s: gesperrt %d nach %d s Lauf\n", w[i][0], w[i][1], pause, hoch);
        PRUEF(pause && abs(hoch - w[i][2]) <= 2);
        SAUBER();
    }
}

// Ein verbrauchtes Wort im Ring: einmal F22, danach nimmt der Kern den nächsten Platz, auch nach Netz-Aus
static void test_ring_defekt(void)
{
    for (int platz = 0; platz < 32; platz++) {
        warm();
        sim_start(1);
        sim(3);
        S.ee_zelle = 192 + 2 * platz;
        S.ee[S.ee_zelle] = 0x55;                           // Rest, der nie gültig ist
        S.ee[S.ee_zelle + 1] = 0x00;
        int f22 = 0;
        for (int i = 0; i < 80 && f22 < 3; i++) {
            or_merk_soll = (uint8_t)(1 + i % 7);           // erzwingt einen neuen Eintrag
            PRUEF(SIM_BIS(!or_ring_offen() || or_verriegelt, 5));
            if (or_verriegelt) {
                f22++;
                sim(0.2);
                PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_OK);
                sim(1);
                PRUEF(!or_verriegelt);
                continue;
            }
            uint8_t m = or_merk_ist, v = or_marke_ist;
            if (i % 7 == 3) {
                or_einst_init();                           // liest wie nach Netz-Ein: der jüngste Eintrag, auch über die Lücke hinweg
                PRUEF(or_merk_ist == m && or_marke_ist == v && !or_ring_offen());
            }
        }
        PRUEF(f22 >= 1 && f22 <= 3);
        S.ee_zelle = 0;
    }
}

static void test_steht_nicht(void)
{
    printf("Kein Fehlalarm: zwei Stunden Halten bei ein- bis dreifachem Verlust, Aufheizen, Bezüge\n");
    for (int f = 1; f <= 3; f++) {
        kalt(1.4);
        ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
        S.m.verlust[0] *= f;
        S.m.verlust[1] *= f;
        sim_start(1);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 3600));
        sim(600);
        uint32_t aus[2] = {0, 0};
        double tief[2] = {200, 200}, hoch[2] = {0, 0};
        for (int k = 0; k < 720000; k++) {
            sim_schritt();
            for (int i = 0; i < 2; i++) {
                aus[i] += or_ausgesetzt[i] != 0;
                tief[i] = fmin(tief[i], S.m.ts[i]);
                hoch[i] = fmax(hoch[i], S.m.ts[i]);
            }
        }
        printf("  Verlust × %d: Kaffee %.2f bis %.2f °C, Dampf %.2f bis %.2f °C, ausgesetzt %u und %u s\n", f, tief[0], hoch[0], tief[1], hoch[1], aus[0] / 100, aus[1] / 100);
        // Kontrollpausen auch genau auf dem Soll: Ein Fühler, der dort einfriert, fiele sonst nie auf. Sie kosten im Leerlauf unter 1 K
        PRUEF(!or_verriegelt && (f > 1 || (aus[0] < 28000 && aus[1] < 20000)) && aus[0] < 90000 && aus[1] < 72000);
        PRUEF(hoch[0] - tief[0] < (f == 3 ? 3.4 : f == 2 ? 1.7 : 1) && hoch[1] - tief[1] < (f == 3 ? 5 : 2.5));
        // Dreifacher Verlust und dazu zwanzig schnelle Bezüge: Der Dampfkessel bekommt kaum Heizung und fällt wie ein gelöster Fühler.
        // Mit einer erfundenen Fühlerkurve kommt dort F07, mit bis zu 2,5-fachem Verlust in 160 Abläufen mit zwei Kurven nie
        if (f == 3) break;
        for (int k = 0; k < 20; k++) {                     // zwanzig Bezüge, kurz hintereinander
            S.m.hebel = true;
            sim(28);
            S.m.hebel = false;
            sim(k % 3 ? 25 : 100);
        }
        PRUEF(!or_verriegelt);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 900) && !or_verriegelt);
    }
}

// Der Dampfkessel wärmt den Kaffeekessel mit: Ohne Heizung fällt der dann nur wenige mK/s, umso langsamer, je kleiner der Abstand zum
// Raum und je heißer der Dampf. 6e-4 passt mit dem Verlust des Modells zu den gemessenen 12 mK/s bei 93 und 122 °C
static void test_mitgewaermt(void)
{
    static const int soll[][2] = {{8500, 12600}, {8500, 12200}, {8800, 12600}, {9300, 12600}};
    printf("Kein Fehlalarm: drei Stunden Leerlauf, der Dampfkessel wärmt den Kaffeekessel mit\n");
    for (size_t s = 0; s < sizeof soll / sizeof soll[0]; s++)
        for (int k = 4; k <= 6; k += 2)
        for (int u = 20; u <= 28; u += u == 22 ? 6 : 1) {  // warme Küche: Der Kaffeekessel braucht kaum noch Heizung
            kalt(1.4);
            S.m.t_umg = u;
            ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
            ee_einst(RR_E_SOLL_KAFFEE, soll[s][0]);
            ee_einst(RR_E_SOLL_DAMPF, soll[s][1]);
            S.kopplung = k * 1e-4;
            sim_start(1);
            PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 3600));
            uint32_t aus = 0;
            double tief = 200;
            sim(600);
            for (int n = 0; n < 1080000 && !or_verriegelt; n++) {
                sim_schritt();
                aus += or_ausgesetzt[0] != 0;
                tief = fmin(tief, S.m.ts[0]);
            }
            PRUEF(!or_verriegelt && tief > soll[s][0] / 100.0 - 1.5);
            printf("  Soll %d/%d, Kopplung %de-4, %d °C: Fehler %X, Kaffee mindestens %.2f °C, ausgesetzt %u s\n", soll[s][0] / 100, soll[s][1] / 100, k, u, (unsigned)or_verriegelt, tief, aus / 100);
        }
}

// Schwache, träge Heizung und träger Fühler: Der Kaffeekessel steigt nach einer Pause kaum
static void test_traege(void)
{
    printf("Kein Fehlalarm: drei Stunden Leerlauf mit träger Heizung und trägem Fühler\n");
    const double alt = sim_leistung;
    for (int l = 0; l < 3; l++)
        for (int s = 0; s < 3; s++) {
            sim_leistung = 1 + .04 * l;
            kalt(1.4);
            S.m.t_umg = 25;
            S.m.tau_heiz = 16;
            S.m.tau_fuehler = 7;
            S.m.verlust[0] *= .55;
            ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
            ee_einst(RR_E_SOLL_KAFFEE, 9100 + 200 * s);
            sim_start(1);
            sim(10800);
            PRUEF(!or_verriegelt && or_zustand == RR_Z_BEREIT);
        }
    sim_leistung = alt;
}

// Ein loser Fühler wird im warmen Gehäuse langsam wärmer: Das ist kein Beweis, dass er am Kessel sitzt
static void test_steigt(void)
{
    static const double art[][2] = {{3000, 0}, {5000, 0}, {0, 1}, {0, 2}, {0, 4}, {0, 8}};   // Zeitkonstante in s oder mK/s
    printf("Loser Fühler steigt langsam\n");
    for (int i = 0; i < 2; i++)
    for (size_t a = 0; a < sizeof art / sizeof art[0]; a++) {
        warm();
        ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
        S.m.verlust[0] *= 0.55;
        PRUEF(bis_bereit());
        sim(600);
        const double soll = i ? 122 : 93;
        S.m.ts[i] = i ? 105 : 85;
        S.lose_t[i] = soll - .1;
        S.lose_tau[i] = art[a][0] > 0 ? art[a][0] : 1e9;
        uint32_t s = 0;
        for (; s < 360000 && !or_verriegelt; s++) {
            sim_schritt();
            if (S.m.ts[i] < soll - .05) S.m.ts[i] += art[a][1] * 1e-5;
        }
        sim(60);
        PRUEF(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE + i) && S.m.tmax[i] < (i ? 150 : 112) && s < 90000);   // binnen 15 min
        printf("  %s, %s %.0f: F0%d nach %u s, Kessel höchstens %.1f °C\n", i ? "Dampf" : "Kaffee", art[a][1] > 0 ? "mK/s" : "Zeitkonstante", art[a][1] > 0 ? art[a][1] : art[a][0], 6 + i, (unsigned)s / 100, S.m.tmax[i]);
    }
}

// Kaltstart wie gemessen: Die Brühgruppe zieht noch Wärme, der Kaffeekessel braucht 24 bis 33 % zum Halten. Eine Pause von 24 s
// kostete dort 2,9 K, ein Kontrollpuls darf das nicht. Andere Fühler (ntc_test.py) lösen anders auf, sie bekommen 0,1 K mehr
#ifdef OR_FREMDE_FUEHLER
#define SCHWANKT_K 1.0
#else
#define SCHWANKT_K .9
#endif
static void test_durchwaermen(void)
{
    static const int soll[] = {85, 93, 96, 98, 100};
    printf("Kaltstart nach Messung: Kontrollpulse statt Pausen am Kaffeekessel\n");
    for (size_t n = 0; n < sizeof soll / sizeof soll[0]; n++) {
        sim_neu(22.1, 23.8, 1.4);
        sim_gemessen();
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        ee_einst(RR_E_SOLL_KAFFEE, soll[n] * 100);
        ee_einst(RR_E_SOLL_DAMPF, 12300);
        ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
        sim_start(1);
        PRUEF(SIM_BIS(or_t[0] >= soll[n] * 100 - 30, 900));
        sim(60);
        int pausen = 0, pulse = 0;
        double tief[2] = {200, 200}, hoch = 0;
        bool aus = false, puls = false;
        for (int s = 0; s < 720000; s++) {
            sim_schritt();
            pausen += or_ausgesetzt[0] && !aus;
            pulse += or_puls && !puls;
            aus = or_ausgesetzt[0];
            puls = or_puls;
            tief[s > 90000] = fmin(tief[s > 90000], or_t[0] / 100.0);
            hoch = fmax(hoch, or_t[0] / 100.0);
        }
        printf("  Soll %d °C: %d Pausen, %d Pulse in 2 h, beim Durchwärmen bis %.2f K, danach bis %.2f K darunter, %.2f K darüber\n", soll[n], pausen, pulse,
               soll[n] - tief[0], soll[n] - tief[1], hoch - soll[n]);
        PRUEF(!pausen && pulse && !or_verriegelt);
        PRUEF(tief[0] > soll[n] - SCHWANKT_K && tief[1] > soll[n] - SCHWANKT_K && hoch < soll[n] + SCHWANKT_K);
    }
}

// Ein Kaffeekessel, der kaum Wärme verliert, hält mit 3 bis 7 %. Der Kontrollpuls rechnet seine Dauer aus der Leistung und käme dort auf 100 s
static void test_puls_dauer(void)
{
    printf("Kontrollpuls bei wenig Halteleistung\n");
    for (int p = 3; p <= 7; p++) {
        sim_neu(93, 122, 1.4);
        sim_gemessen();
        sim_nah(0);
        S.kopplung = S.gruppe_g = 0;
        S.m.verlust[0] = p * .01 * S.m.rate100[0] / (93 - 22);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
        sim_start(1);
        sim(600);
        int lang = 0, laengste = 0, pulse = 0, stell = 0;
        double tief = 200;
        for (int s = 0; s < 1440000; s++) {
            sim_schritt();
            lang = or_puls ? lang + 1 : 0;
            pulse += lang == 1;
            laengste = lang > laengste ? lang : laengste;
            tief = fmin(tief, or_t[0] / 100.0);
            stell += or_stell[0];
        }
        printf("  %d %% zum Halten: im Mittel %.1f %%, %d Pulse in 4 h, längster %.1f s, Kessel höchstens %.2f K unter Soll\n", p, stell / 1440000.0, pulse, laengste / 100.0, 93 - tief);
        PRUEF(pulse && laengste <= 2500 && tief > 92 && !or_verriegelt);
        // Der Fühler friert unter dem Soll ein: Kein Beweis beendet den Puls, er läuft seine ganze Zeit. Am Soll heizt der Regler unter 3 %, der
        // Kessel kühlt dann nur ab, und F06 kommt zu Recht nicht
        PRUEF(SIM_BIS(or_t[0] <= 9300 - 15 && or_t[0] >= 9300 - 30, 3600));
        S.lose_tau[0] = 1e9;
        lang = laengste = 0;
        double heiss = 0;
        for (int s = 0; s < 360000 && !or_verriegelt; s++) {
            sim_schritt();
            lang = or_puls ? lang + 1 : 0;
            laengste = lang > laengste ? lang : laengste;
            heiss = fmax(heiss, S.m.tw[0]);
        }
        printf("      Fühler steht: längster Puls %.1f s, Kessel höchstens %.1f °C\n", laengste / 100.0, heiss);
        PRUEF(laengste > 1000 && laengste <= 2500 && heiss < 95);
    }
}

// Kaffee mit 100 °C: Nach einem Bezug heizt der Regler über das Soll hinaus, gemessen an der Maschine mit offenem Dampfhahn bei 96 °C auf 98,4 °C.
// Bis zur Abschaltgrenze (105 °C) muss genug Abstand bleiben, auch mit mehr Netzspannung
static void test_hundert(void)
{
    static const int dauer[] = {10, 15, 20, 27, 35, 45, 60}, soll[] = {96, 98, 100};
    static const double anfang[][2] = {{12, 8}, {16, 8}, {20, 7}};   // ml/s in den ersten Sekunden, bis der Kaffee bremst: Der Kessel fällt um 6 bis 9 K
    const double merk = sim_leistung;
    printf("Kaffee-Soll 100 °C: Bezug bei offenem Dampfhahn, Abstand zur Abschaltgrenze\n");
    for (int l = 10; l <= 12; l++)
        for (size_t n = 0; n < sizeof soll / sizeof soll[0]; n++) {
            double auf = 0, tief = 200, hoch = 0;
            for (int f = 0; f < 3; f++)
                for (size_t d = 0; d < sizeof dauer / sizeof dauer[0]; d++) {
                    sim_neu(22, 22, 1.4);
                    sim_gemessen();
                    for (int i = 0; i < 2; i++) S.m.rate100[i] *= l / 10.;   // gemessen, dazu 5 und 10 % mehr Spannung
                    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
                    ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
                    ee_einst(RR_E_SOLL_KAFFEE, soll[n] * 100);
                    ee_einst(RR_E_SOLL_DAMPF, 12300);
                    sim_start(1);
                    for (int s = 0; s < (d & 1 ? 180000 : 90000); s++) sim_schritt(), auf = fmax(auf, or_t[0] / 100.0);
                    S.dampf_gs = .75;
                    sim(9);
                    S.m.bezug_ml_s = anfang[f][0];
                    S.m.hebel = true;
                    for (int s = 0; s < dauer[d] * 100; s++) {
                        if (s == (int)anfang[f][1] * 100) S.m.bezug_ml_s = 2;
                        sim_schritt();
                        tief = fmin(tief, or_t[0] / 100.0);
                    }
                    S.m.hebel = false;
                    for (int s = 0; s < 30000; s++) {
                        if (s == 5000) S.dampf_gs = 0;
                        sim_schritt();
                        hoch = fmax(hoch, or_t[0] / 100.0);
                    }
                    PRUEF(!or_verriegelt);
                }
            printf("  Soll %d °C, Heizung %d %%: Aufheizen bis %.2f, im Bezug %.2f, danach bis %.2f °C\n", soll[n], l * 10, auf, tief, hoch);
            PRUEF(fmax(auf, hoch) < 104.5);
        }
    sim_leistung = merk;
}

// Große Entnahme am Dampfkessel. Gemessen an der Maschine: Der leere Kessel war nach 19 s wieder voll, davor liefen bei offenem Hahn schon 10 s hinein.
// Mit 1,0 l bis zur Sonde (Modell) sind das 34 bis 53 ml/s statt der angenommenen 25
static bool entnahme_bereit(double rate, int zeit)
{
    sim_neu(93, 123, 1.05);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
    ee_einst(RR_E_SOLL_DAMPF, 12300);
    ee_einst(RR_E_FUELLZEIT_MAX_S, zeit);
    S.fuell_ml_s = rate;
    sim_start(1);
    if (!bis_bereit()) return false;
    sim(60);
    return or_marke_ist == OR_M_VOLL && S.evc_ms == 0;
}
static double gefuellt(uint32_t e0) { return (S.evc_ms - e0) / 1000.0; }
// Die Sonde flattert im heißen, vollen Kessel: 2,5 s nass, dann trocken. Nur die erste Füllung darf als große Entnahme gelten, denn vorher war sie
// lange nass. Danach gilt die Summe von 10 s wie mit 1.9 (dort sperrte F12 nach 10,0 bis 10,6 s), sonst füllte jedes kurze „nass“ neu
static void test_flattert_heiss(void)
{
    static const int periode[] = {6, 12, 30, 39, 48};
    printf("Sonde flattert bei 123 °C\n");
    for (size_t p = 0; p < sizeof periode / sizeof periode[0]; p++)
        for (int z = 30; z <= 45; z += 15) {
            PRUEF(entnahme_bereit(25, z));
            sim(900);
            const uint32_t e0 = S.evc_ms;
            uint32_t erste = 0;
            S.flatter_s = periode[p];
            for (int i = 0; i < 360000 && !or_verriegelt; i++) {
                sim_schritt();
                if (!erste && S.evc_ms > e0 && !(S.aus & OR_A_EV_C)) erste = S.evc_ms - e0;
            }
            const double summe = gefuellt(e0);
            printf("  Periode %2d s, Füllzeit %d s: F12 nach %.1f s Füllen, davon die erste Füllung %.1f s\n", periode[p], z, summe, erste / 1000.0);
            PRUEF(alles_aus(RR_F_FUELLZEIT) && erste <= (uint32_t)z * 1000 + 200 && summe <= erste / 1000.0 + 10.7);
        }
}

// Alles Füllen im Betrieb zusammen: höchstens 60 s in jeder beliebigen Stunde. Eine leere Entnahme nach der anderen, begonnen zu verschiedenen
// Zeiten. Bis zur Durchsicht sprang der Zähler alle 3600 s auf 0, um diese Grenze herum gingen 90 s in 8 min
static void test_stunde(void)
{
    static uint32_t bis[9001];
    double viel = 0, kurz = 0;
    int fragen = 0, laeufe = 0;
    for (int ab = 2000; ab <= 3800; ab += 150, laeufe++) {
        PRUEF(entnahme_bereit(34, 45));
        while (S.jetzt < (uint32_t)ab * 1000) sim(1);
        int n = 0;
        bis[0] = S.evc_ms;
        while (n < 9000 && !or_verriegelt) {
            if (or_marke_ist == OR_M_VOLL && !or_fuellt && or_t[1] >= 10700 && or_sonde[0] == RR_S_NASS) S.m.pegel = .05;
            sim(1);
            bis[++n] = S.evc_ms;
            const double h = (bis[n] - bis[n > 3600 ? n - 3600 : 0]) / 1000.0, m = (bis[n] - bis[n > 480 ? n - 480 : 0]) / 1000.0;
            if (h > viel) viel = h;
            if (m > kurz) kurz = m;
        }
        fragen += alles_aus(RR_F_FUELLZEIT);
    }
    printf("Füllen im Betrieb: in jeder Stunde höchstens %.1f s, in 8 min höchstens %.1f s, F12 in %d von %d Läufen\n", viel, kurz, fragen, laeufe);
    PRUEF(viel <= 60.2 && viel > 55 && fragen == laeufe);
}

static void test_entnahme(void)
{
    static const double rate[] = {25, 34, 53};
    static const int zeit[] = {30, 45};
    printf("Große Entnahme am Dampfkessel: Füllen bis zur eingestellten Füllzeit\n");
    for (int z = 0; z < 2; z++)
        for (int r = 0; r < 3; r++) {
            // Der Kessel ist leer. Der Hahn geht gleich zu, oder wie gemessen erst nach 10 s Füllen
            uint32_t e0;
            double voll[2], dauer[2];
            bool frage[4];
            for (int h = 0; h < 2; h++) {
                PRUEF(entnahme_bereit(rate[r], zeit[z]));
                e0 = S.evc_ms;
                S.m.pegel = .05;
                S.zapf_ml_s = h ? 80 : 0;
                PRUEF(SIM_BIS(gefuellt(e0) >= 10, 20));
                S.zapf_ml_s = 0;
                (void)SIM_BIS(or_verriegelt || !or_fuellt, 60);
                voll[h] = gefuellt(e0);
                frage[h] = verriegelt(RR_F_FUELLZEIT);
                const double braucht = 950 / rate[r] + (h ? 10 : 0);
                PRUEF(frage[h] == (braucht > zeit[z]) && (frage[h] || (S.m.pegel < 1.1 && fabs(voll[h] - braucht) < 2)));
                sim(1500);
                PRUEF(frage[h] || (or_zustand == RR_Z_BEREIT && or_marke_ist == OR_M_VOLL));   // wieder heiß, die nächste große Entnahme geht
            }
            // Hahn 20 und 40 s offen. Gefüllt wird in Stücken, sobald die Sonde trocken ist. Ist der Kessel danach unter 107 °C, gilt bis zum
            // Aufheizen wieder die strenge Regel: noch 10 s in Summe, dann kommt die Frage
            for (int h = 0; h < 2; h++) {
                PRUEF(entnahme_bereit(rate[r], zeit[z]));
                e0 = S.evc_ms;
                S.zapf_ml_s = 40;
                sim(h ? 40 : 20);
                S.zapf_ml_s = 0;
                (void)SIM_BIS(or_verriegelt, 60);
                dauer[h] = gefuellt(e0);
                frage[2 + h] = verriegelt(RR_F_FUELLZEIT);
                PRUEF(dauer[h] <= zeit[z] + 10.3 && dauer[h] > 10 && (h || rate[r] < 30 || !frage[2]));
                PRUEF(frage[2 + h] || or_sonde[0] == RR_S_NASS);
            }
            // Bleibt der Hahn offen, endet das Füllen mit der eingestellten Zeit, und dann kommt die Frage
            PRUEF(entnahme_bereit(rate[r], zeit[z]));
            e0 = S.evc_ms;
            S.zapf_ml_s = 80;
            PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), 90) && fabs(gefuellt(e0) - zeit[z]) < .3);
            sim(120);
            PRUEF(alles_aus(RR_F_FUELLZEIT) && gefuellt(e0) < zeit[z] + .3);
            // Die Sonde meldet auf Betriebstemperatur für immer trocken, der Kessel ist voll: so viel läuft bis zur Frage hinein
            PRUEF(entnahme_bereit(rate[r], zeit[z]));
            e0 = S.evc_ms;
            const double p0 = S.m.pegel;
            S.sonde_zwang = RR_S_TROCKEN;
            PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), zeit[z] + 10));
            const double mehr = S.m.pegel - p0;
            sim(.5);                                           // im selben Takt ist die Marke noch nicht geschrieben (LIESMICH „Was bleibt“)
            for (int i = 0; i < 5; i++) {                      // danach nichts mehr, auch nicht über Netz-Aus
                sim_start(1);
                sim(60);
            }
            PRUEF(alles_aus(RR_F_FUELLZEIT) && gefuellt(e0) < zeit[z] + .3);
            printf("  Füllzeit %d s, %.0f ml/s: leerer Kessel %.1f s%s, Hahn erst nach 10 s zu %.1f s%s, Hahn 20 s %.1f s%s, 40 s %.1f s%s; Sonde falsch trocken: %.2f l bis zur Frage\n", zeit[z], rate[r],
                   voll[0], frage[0] ? " (Frage)" : "", voll[1], frage[1] ? " (Frage)" : "", dauer[0], frage[2] ? " (Frage)" : "", dauer[1],
                   frage[3] ? " (Frage)" : "", mehr);
        }
    // Netz-Aus mitten im Füllen, der Kessel ist noch über 107 °C: Die Marke steht auf „begonnen“, also bleiben 5 s
    for (int k = 1; k <= 25; k += 4) {
        PRUEF(entnahme_bereit(25, 30));
        S.sonde_zwang = RR_S_TROCKEN;
        PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 5));
        sim(k);
        const uint32_t e0 = S.evc_ms;
        for (int i = 0; i < 4; i++) {
            sim_start(1);
            sim(60);
        }
        PRUEF(alles_aus(RR_F_FUELLZEIT) && gefuellt(e0) < 5.3);
    }
    // Standby mitten im Füllen und wieder an: ebenso
    PRUEF(entnahme_bereit(25, 45));
    S.sonde_zwang = RR_S_TROCKEN;
    PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 5));
    sim(12);
    PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
    sim(5);
    uint32_t e1 = S.evc_ms;
    PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
    PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), 20) && gefuellt(e1) < .3);
    // Fehlerbild der Originalmaschine beim Kaltstart: auch mit 45 s nach 10 s Schluss
    for (int z = 0; z < 2; z++) {
        sim_neu(93, 102, 1.05);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        ee_einst(RR_E_FUELLZEIT_MAX_S, zeit[z]);
        S.m.pegel = 1.4;
        sim_start(1);
        sim(5);
        S.sonde_zwang = RR_S_TROCKEN;
        e1 = S.evc_ms;
        PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), 14) && gefuellt(e1) <= 10.2);
    }
    // Stundengrenze 60 s: zwei große Entnahmen gehen, die dritte fragt. Nach einer bleibt Platz für das normale Nachfüllen
    PRUEF(entnahme_bereit(34, 45));
    e1 = S.evc_ms;
    int n = 0;
    for (; n < 5 && !or_verriegelt; n++) {
        S.m.pegel = .05;
        PRUEF(SIM_BIS(S.aus & OR_A_EV_C, 5));
        (void)SIM_BIS(or_verriegelt || !or_fuellt, 60);
        if (!or_verriegelt) sim(1200);
    }
    printf("  Leerer Kessel alle 20 min: die %d. Füllung endet mit der Frage, %.1f s in der Stunde\n", n, gefuellt(e1));
    PRUEF(n == 3 && alles_aus(RR_F_FUELLZEIT) && gefuellt(e1) < 60.3);
    PRUEF(entnahme_bereit(34, 45));
    e1 = S.evc_ms;
    S.m.pegel = .05;
    sim(600);
    for (n = 0; n < 5; n++) {
        S.m.pegel = .9;
        sim(300);
        PRUEF(!or_verriegelt && S.m.pegel > .99);
    }
    printf("  Leerer Kessel und fünfmal normales Nachfüllen in 35 min: %.1f s\n", gefuellt(e1));
}

// Dampfhahn wie über 60 s ganz offen. Die Pause bleibt, denn auch ein gelöster Fühler sähe so aus. Sie endet aber mit dem ersten
// Beweis: gemessen fiel er 6 s nach dem Abschalten um 0,3 K. Mit 1.9 heizte der Kessel dort 41 s lang nicht
static void test_hahn_offen(void)
{
    static const int soll[] = {123, 126};
    static const double gs[] = {.6, .75, .9};
    printf("Dampfhahn lange offen, nach Messung\n");
    for (int k = 0; k < 2; k++)
        for (int g = 0; g < 3; g++)
            for (int bez = 0; bez < 2; bez++) {            // dazu drei Bezüge mit durchgehend Milch
                sim_neu(96, soll[k], 1.4);
                sim_gemessen();
                sim_nah(0);
                S.gruppe_g = 0;
                S.m.rate100[1] = .33;
                S.m.tau_heiz = 2;
                S.m.tau_fuehler = 3;
                ee_einst(RR_E_KENNLINIE_BELEGT, 1);
                ee_einst(RR_E_SOLL_KAFFEE, 9600);
                ee_einst(RR_E_SOLL_DAMPF, soll[k] * 100);
                ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
                PRUEF(bis_bereit());
                sim(600);
                int laenge = 0, laengste = 0, zusammen = 0;
                double tief = 200;
                S.dampf_gs = gs[g];
                for (int s = 0; s < (bez ? 18000 : 7800); s++) {
                    S.m.hebel = bez && s % 6000 < 2800;
                    sim_schritt();
                    laenge = or_ausgesetzt[1] ? laenge + 1 : 0;
                    laengste = laenge > laengste ? laenge : laengste;
                    zusammen += laenge > 0;
                    tief = fmin(tief, or_t[1] / 100.0);
                }
                S.dampf_gs = 0;
                S.m.hebel = false;
                printf("  Soll %d °C, %.2f g/s, %s: Kessel bis %.1f °C, Heizung ausgesetzt %.1f s, am Stück höchstens %.1f s\n", soll[k], gs[g],
                       bez ? "180 s mit 3 Bezügen" : "78 s", tief, zusammen / 100.0, laengste / 100.0);
                PRUEF(!or_verriegelt && laengste < 1300);
                PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT && td() > soll[k] - 3, 600) && !or_verriegelt);
            }
}

// Servicehahn: Der Kessel läuft ganz oder halb leer, kaltes Wasser strömt nach. Der Fühler folgt erst nach und fällt noch unter 90 °C, während
// die Heizung längst voll läuft. Einmal hielt der Wächter das an der Maschine für einen gelösten Fühler (F07 bei 87 °C, rund 2 min danach)
static void leeren_start(double rate, double tau)
{
    sim_neu(96, 124, 1.05);
    sim_gemessen();
    S.m.tau_fuehler = tau;
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_SOLL_KAFFEE, 9600);
    ee_einst(RR_E_SOLL_DAMPF, 12400);
    ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
    ee_einst(RR_E_FUELLZEIT_MAX_S, 45);
    S.fuell_ml_s = rate;
    PRUEF(bis_bereit());
    sim(300);
}
static void test_servicehahn(void)
{
    static const double zapf[] = {20, 40, 60, 90}, dauer[] = {8, 15, 25, 35, 60, 120}, rate[] = {25, 34, 53, 70}, tau[] = {3, 12.4, 20, 30};
    int laeufe = 0, fragen = 0, unter = 0, falsch = 0;
    double tief = 200;
    printf("Servicehahn: Kessel läuft leer, füllt nach und heizt wieder auf\n");
    for (int z = 0; z < 4; z++)
        for (int d = 0; d < 6; d++)
            for (int r = 0; r < 4; r++)
                for (int f = 0; f < 4; f++) {
                    double t = 200;
                    bool frage = false;
                    leeren_start(rate[r], tau[f]);
                    S.zapf_ml_s = zapf[z];
                    for (int s = 0; s < 120000 && !(or_verriegelt & ~OR_BIT32(RR_F_FUELLZEIT)); s++) {
                        if (s == (int)(dauer[d] * 100)) S.zapf_ml_s = 0;
                        if (verriegelt(RR_F_FUELLZEIT) && !S.zapf_ml_s && s % 500 == 0) {      // „Weiter füllen?“ Ja, sobald der Hahn zu ist
                            frage = or_weiter = 1;             // wie die Taste am Display (or_anzeige.c)
                            PRUEF_GL(befehl(RR_B_QUITTIEREN, RR_F_FUELLZEIT), RR_OK);
                            PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
                        }
                        sim_schritt();
                        t = fmin(t, td());
                    }
                    laeufe++;
                    fragen += frage;
                    unter += t < 90;
                    tief = fmin(tief, t);
                    if (or_verriegelt || or_zustand != RR_Z_BEREIT || td() < 122) {
                        if (!falsch++) printf("  zuerst: %.0f ml/s, %.0f s, Füllen %.0f ml/s, Fühler %.0f s: Fehler %lx bei %.1f °C\n", zapf[z], dauer[d], rate[r], tau[f],
                                              (unsigned long)or_verriegelt, td());
                    }
                    PRUEF(S.m.tmax[1] < 131);
                }
    printf("  %d Abläufe, %d unter 90 °C (bis %.0f °C), %d mit der Frage nach dem Füllen, %d mit Fehlalarm\n", laeufe, unter, tief, fragen, falsch);
    PRUEF(!falsch && unter > laeufe / 2);
    // Gegenprobe: Der Fühler löst sich beim Leeren oder danach. Der Kessel darf dadurch nicht heißer werden als ohne Entnahme
    double heiss = 0;
    int n = 0;
    for (int d = 0; d < 4; d++)
        for (int r = 0; r < 4; r++)
            for (int ab = 0; ab < 120; ab += 20)
                for (int l = 0; l < 2; l++) {
                    leeren_start(rate[r], 12.4);
                    S.zapf_ml_s = 40;
                    for (int s = 0; s < 90000 && !or_verriegelt; s++) {
                        if (s == (int)(dauer[d] * 100)) S.zapf_ml_s = 0;
                        if (s == ab * 100) {
                            S.nah_g = 0;                       // die Heizung daneben spürt er dann auch nicht mehr
                            S.lose_tau[1] = l ? 300 : 60;
                            S.lose_t[1] = 30;
                        }
                        sim_schritt();
                    }
                    PRUEF(or_verriegelt);
                    n++;
                    heiss = fmax(heiss, S.m.tmax[1]);
                }
    printf("  Gegenprobe, Fühler löst sich dabei: %d Abläufe, alle mit Fehler, Kessel höchstens %.1f °C\n", n, heiss);
    PRUEF(heiss < grenze_l(1, 133.5));
    // Was das kalte Wasser schluckt, gilt nur einmal: Nach F07 mit losem Fühler, Quittieren und Einschalten zählt es nicht weiter
    leeren_start(25, 12.4);
    S.zapf_ml_s = 40;
    sim(25);
    S.zapf_ml_s = 0;
    sim(30);
    S.nah_g = 0;
    S.lose_tau[1] = 60;
    S.lose_t[1] = 30;
    PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_DAMPF), 600));
    for (int i = 0; i < 3; i++) {
        PRUEF(SIM_BIS(befehl(RR_B_QUITTIEREN, RR_F_KEIN_ANSTIEG_DAMPF) == RR_OK, 2400));
        PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
        PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_DAMPF), 300));
    }
    PRUEF(S.m.tmax[1] < grenze_l(1, 133.5));
}

// Beginnt ein Bezug mitten in einer Pause des Kaffeekessels, beweist das kalte Wasser, dass der Fühler sitzt: Er heizt gleich weiter
static void test_bezug_in_pause(void)
{
    printf("Bezug mitten in der Kontrollpause am Kaffeekessel\n");
    for (int ab = 2; ab < 14; ab += 3) {
        double tief[2] = {200, 200};
        for (int mit = 0; mit < 2; mit++) {
            sim_neu(96, 123, 1.4);
            sim_gemessen();
            ee_einst(RR_E_KENNLINIE_BELEGT, 1);
            ee_einst(RR_E_SOLL_KAFFEE, 9600);
            ee_einst(RR_E_SOLL_DAMPF, 12300);
            ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
            PRUEF(bis_bereit());
            if (mit) {
                or_test_aus2 = 1u << (OR_P_PULS - 32);     // sonst käme die Pause gar nicht erst
                PRUEF(SIM_BIS(or_ausgesetzt[0], 3600));
                or_test_aus2 = 0;
                sim(ab);
                PRUEF(or_ausgesetzt[0]);
            } else sim(600);
            S.m.hebel = true;
            if (mit) PRUEF(SIM_BIS(!or_ausgesetzt[0], 16));
            uint32_t t0 = S.jetzt;
            while (S.jetzt - t0 < 28000) {
                sim_schritt();
                tief[mit] = fmin(tief[mit], S.m.tw[0]);
                if (S.jetzt - t0 > 1000) PRUEF(!or_ausgesetzt[0]);
            }
            S.m.hebel = false;
            sim(300);
            PRUEF(!or_verriegelt);
        }
        printf("  Bezug %d s nach Beginn der Pause: Kessel bis %.1f °C, ohne Pause %.1f °C\n", ab, tief[1], tief[0]);
    }
}

// Dampfentnahme an, aus, an. Liefert false, wenn ein Fehler verriegelt
static bool dampfen(double gs, double an, double aus, int n)
{
    warm();
    if (!bis_bereit()) return false;
    double tief = 200;
    uint32_t pause = 0;
    for (int i = 0; i < n; i++) {
        S.dampf_gs = gs;
        for (int k = 0; k < an * 100; k++) {
            sim_schritt();
            tief = fmin(tief, td());
            pause += or_ausgesetzt[1] != 0;
        }
        S.dampf_gs = 0;
        sim(aus);
        if (or_verriegelt) return false;
    }
    if (!or_test_aus2) printf("  Dampf %.1f g/s, %d × %.0f s: Kessel bis %.1f °C, Heizung davon %.0f s ausgesetzt, kein Fehler\n", gs, n, an, tief, pause / 100.0);
    if (n <= 5 && an <= 45 && pause) return false;     // eine Kanne Milch merkt davon nichts
    return SIM_BIS(or_zustand == RR_Z_BEREIT && td() > 119, 600) && !or_verriegelt;
}
// Füllen bricht eine Kontrollpause ab. Der Dampfkessel braucht danach die volle Heizzeit, nicht nach 15 s die nächste Pause
static void test_pause_beim_fuellen(void)
{
    warm();
    PRUEF(bis_bereit());
    S.dampf_gs = 1.2;
    PRUEF(SIM_BIS(or_ausgesetzt[1], 600));
    S.m.pegel = 0.9;
    PRUEF(SIM_BIS(or_fuellt, 60) && SIM_BIS(!or_fuellt, 60) && !or_ausgesetzt[1]);
    PRUEF(!SIM_BIS(or_ausgesetzt[1], 40) && !or_verriegelt);
}
static bool w_dampfen(void)
{
    return dampfen(1.0, 45, 90, 5) && dampfen(1.0, 40, 30, 10) && dampfen(1.5, 120, 60, 2) && dampfen(3.0, 150, 60, 1) && dampfen(0.45, 900, 60, 1);
}

// Dampf-SSR klebt, das Ventil hält die Temperatur
static bool haelt(double start, double ventil, int soll, bool standby)
{
    sim_neu(93, start, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_SOLL_DAMPF, soll);
    sim_start(standby ? 4 : 1);
    sim(3);
    S.m.ssr_klebt[1] = true;
    S.ventil_auf = ventil;
    uint32_t t0 = S.jetzt;
    bool ok = SIM_BIS(alles_aus(RR_F_SSR_KLEBT_DAMPF), 600);
    if (ok && !or_test_aus2) printf("  SSR Dampf klebt, Ventil bei %.0f °C, %s: F11 nach %.0f s, noch %.2f l\n", ventil, standby ? "Standby" : "Betrieb", (S.jetzt - t0) / 1000.0, S.m.pegel);
    return ok && S.m.pegel > 1.0;
}
static bool w_haelt(void)
{
    return haelt(131, 131, 12600, true) && haelt(127, 127, 12600, true) && haelt(126, 127, 12500, false) && haelt(130, 131, 12600, false) &&
           haelt(99.5, 99.5, 12200, true);             // Dampfhahn oder Entlüfter offen
}

static void netz_aus_ein(void)
{
    sim(0.3);                                          // so lange reicht die Spannung für das eine Wort nach dem Abschalten
    sim_start(1);
    sim(3);
}
static bool w_merken(void)
{
    static const uint8_t nr[] = {RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_TROCKEN_KAFFEE, RR_F_TROCKEN_DAMPF,
                                 RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF, RR_F_KEIN_ANSTIEG_KAFFEE};
    for (size_t i = 0; i < sizeof(nr); i++) {
        warm();
        if (!bis_bereit()) return false;
        sim(1);
        uint8_t marke = or_marke_ist;
        or_fehler(nr[i], 0);
        for (int k = 0; k < 3; k++) {
            netz_aus_ein();
            if (!alles_aus(nr[i]) || befehl(RR_B_EIN, 0) != RR_FEHLER_AKTIV || or_marke_ist != marke) return false;
        }
        if (nr[i] == RR_F_KEIN_ANSTIEG_KAFFEE) {       // Netz-Aus und -Ein kürzt die Sperre nicht ab
            if (befehl(RR_B_QUITTIEREN, nr[i]) != RR_URSACHE_BESTEHT) return false;
            sim(1801);
        }
        if (befehl(RR_B_QUITTIEREN, nr[i]) != RR_OK) return false;
        netz_aus_ein();
        if (or_verriegelt || !or_betrieb() || or_marke_ist != marke) return false;
    }
    // F10 kommt oft erst nach F04. Gemerkt wird der schwerere, sonst wäre er nach dem Netz-Aus vergessen
    warm();
    if (!bis_bereit()) return false;
    or_fehler(RR_F_UEBERTEMP_KAFFEE, 0);
    sim(1);
    or_fehler(RR_F_SSR_KLEBT_KAFFEE, 0);
    netz_aus_ein();
    return alles_aus(RR_F_SSR_KLEBT_KAFFEE);
}
static bool w_netzaus(void)
{
    for (int i = 0; i < 2; i++) {
        if (!klebt(i)) return false;
        S.m.ssr_klebt[i] = false;                      // ein Thermostat hat getrennt: nichts steigt mehr
        int nr = RR_F_SSR_KLEBT_KAFFEE + i;
        sim(300);
        if (befehl(RR_B_QUITTIEREN, nr) != RR_URSACHE_BESTEHT || befehl(RR_B_QUITTIEREN, 0) != RR_URSACHE_BESTEHT) return false;
        for (int u = 2; u <= 5; u++) {                 // Neustart ohne Netz-Aus zählt nicht
            sim_start((uint8_t)u);
            sim(3);
            if (befehl(RR_B_QUITTIEREN, nr) != RR_URSACHE_BESTEHT || !verriegelt(nr)) return false;
        }
        sim_start(1);
        sim(3);
        if (!alles_aus(nr) || befehl(RR_B_QUITTIEREN, nr) != RR_OK) return false;
        sim(0.3);
        if (or_zustand != RR_Z_STANDBY || or_verriegelt) return false;
    }
    return true;
}

static bool tausch(double k, double d, double pegel, bool hebel)
{
    sim_neu(k, d, pegel);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.tausch = true;
    sim_start(1);
    if (hebel) {
        sim(8);
        S.m.hebel = true;
        sim(20);
        S.m.hebel = false;
    }
    uint32_t t0 = S.jetzt;
    if (!SIM_BIS(OR_W(KENNLINIE_BELEGT) == 0, 200)) return false;
    double m = fmax(S.m.tmax[0], S.m.tmax[1]);
    if (!or_test_aus2) printf("  Fühler vertauscht bei %.0f/%.0f °C: erkannt nach %.0f s, Kessel höchstens %.1f °C\n", k, d, (S.jetzt - t0) / 1000.0, m);
    sim(1);
    if (or_zustand != RR_Z_STANDBY || S.aus || or_verriegelt || !(S.st.fehler_aktiv & (1u << RR_F_KEINE_KENNLINIE))) return false;
    if (befehl(RR_B_EIN, 0) != RR_KEINE_KENNLINIE) return false;
    sim(70);
    sim_start(1);                                      // bleibt auch nach Aus und Ein so
    sim(30);
    return OR_W(KENNLINIE_BELEGT) == 0 && S.aus == 0 && fmax(S.m.tmax[0], S.m.tmax[1]) < fmax(k, d) + 15 * sim_leistung;
}
static bool w_tausch(void)
{
    return tausch(20, 20, 1.4, false) && tausch(70, 60, 1.4, false) && tausch(85, 30, 1.4, false) && tausch(20, 20, 0.5, false) &&
           tausch(40, 40, 1.4, true);
}

static bool w_offset(void)                             // −5 K Offset: abgeschaltet wird trotzdem bei 105 und 132 °C im Kessel
{
    for (int i = 0; i < 2; i++) {
        warm();
        ee_einst(i ? RR_E_OFFSET_DAMPF : RR_E_OFFSET_KAFFEE, -500);
        sim_start(1);
        sim(5);
        double g = i ? 132 : 105;
        S.m.tw[i] = S.m.ts[i] = g - 1;
        sim(2);
        if (verriegelt(RR_F_UEBERTEMP_KAFFEE + i)) return false;
        S.m.tw[i] = S.m.ts[i] = g + 1;
        sim(3);
        if (!alles_aus(RR_F_UEBERTEMP_KAFFEE + i)) return false;
    }
    return true;
}

static bool w_lader(void)
{
    static const uint8_t nr[] = {RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF};
    for (size_t i = 0; i < sizeof(nr); i++) {
        warm();
        hd_werte();
        sim_start(4);
        sim(2);
        or_fehler(nr[i], 0);
        sim(0.5);
        int e = befehl(RR_B_BOOTLOADER, (int32_t)RR_BOOTLOADER_MAGIE);
        memset(&or_hd, 0, sizeof(or_hd));
        if (e != RR_FEHLER_AKTIV || or_ende) return false;
    }
    return true;
}

static bool w_stunde(void)                             // Sonde meldet je Minute 3,3 s trocken: Das Konto baut das ab, die Summe nicht
{
    warm();
    if (!bis_bereit()) return false;
    uint32_t e0 = S.evc_ms;
    for (int i = 0; i < 60 && !or_verriegelt; i++) {
        S.m.pegel = 1.2;                               // jemand entnimmt gerade so viel
        S.sonde_zwang = RR_S_TROCKEN;
        sim(2.3);
        S.sonde_zwang = -1;
        sim(57.7);
    }
    return alles_aus(RR_F_FUELLZEIT) && S.evc_ms - e0 <= 60200 && S.evc_ms - e0 > 59000;
}

static bool w_kipp(void)                               // jedes Bit: kein Weiterheizen, der Watchdog startet neu
{
    for (int b = 0; b < 32; b++) {
        warm();
        if (!bis_bereit()) return false;
        or_fehler(RR_F_KEIN_ANSTIEG_KAFFEE, 0);
        sim(0.5);
        or_verriegelt ^= 1u << b;
        sim(0.1);
        if (S.wd_fehlt < 9 || S.aus) return false;
    }
    return true;
}

// Quittieren und wieder einschalten mit einem losen Fühler, so oft man will: Der Kessel schaukelt sich nicht hoch
static void test_quittieren_lose(void)
{
    const double merk = sim_leistung;
    printf("Loser Fühler, neunmal quittiert\n");
    for (int i = 0; i < 2; i++)
        for (int l = 0; l < 3; l++) {
            sim_leistung = 1 + l * .5;
            sim_neu(92, 121, 1.4);
            ee_einst(RR_E_KENNLINIE_BELEGT, 1);
            ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
            S.m.verlust[0] *= .55;                         // gemessen an der Maschine
            sim_start(1);
            sim(300);
            S.lose_t[i] = 25;
            S.lose_tau[i] = 5;
            for (int n = 0; n < 9; n++) {
                PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE + i), 600));
                sim(1700);
                PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_URSACHE_BESTEHT);
                sim(101);
                PRUEF_GL(befehl(RR_B_QUITTIEREN, 0), RR_OK);
                PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
            }
            printf("  %s, Leistung %.1f: höchstens %.1f °C\n", i ? "Dampf " : "Kaffee", sim_leistung, S.m.tmax[i]);
            PRUEF(S.m.tmax[i] < (i ? 155 : 112));
        }
    sim_leistung = merk;
}

// Befunde der dritten Durchsicht
static void test_runde3(void)
{
    const double merk = sim_leistung;
    printf("Pumpe pausiert, Fühler driftet, Fühler reißt in der Probe ab, trockene Abschnitte\n");
    // Hebel oben, aber die Pumpe steht (F25): Es kommt kein kaltes Wasser, also gilt auch die Nachsicht für Bezüge nicht
    sim_neu(93, 122, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_PUMPE_MAX_LAUF_S, 60);
    ee_einst(RR_E_PUMPE_FENSTER_S, 1800);
    sim_start(1);
    sim(10);                                               // Hebel beim Start oben zählte nicht als Bezug
    S.m.hebel = true;
    PRUEF(SIM_BIS(or_pumpe_pause, 200));
    PRUEF(SIM_BIS(S.m.tw[0] > 92, 600));
    S.lose_t[0] = 82;                                      // so weit kühlt auch ein echter Bezug
    S.lose_tau[0] = 5;
    S.m.tmax[0] = 0;
    PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE), 180));
    sim(60);
    printf("  Pumpe pausiert: höchstens %.1f °C\n", S.m.tmax[0]);
    PRUEF(S.m.tmax[0] < grenze_l(0, 107));
    // Friert er Hundertstel unter dem Soll ein, heizt der Regler nur ganz allmählich mehr. Verlust wie gemessen
    static const double knapp[] = {92.95, 92.98, 92.99};
    for (int l = 0; l < 3; l++)
        for (int n = 0; n < 3; n++) {
            sim_leistung = 1 + l * .5;
            sim_neu(93, 122, 1.4);
            ee_einst(RR_E_KENNLINIE_BELEGT, 1);
            ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
            S.m.verlust[0] *= .55;
            sim_start(1);
            sim(600);
            S.lose_t[0] = knapp[n];
            S.lose_tau[0] = .5;
            PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE), 10800));
            sim(60);
            printf("  Eingefroren bei %.2f °C, Leistung %.1f: höchstens %.1f °C\n", knapp[n], sim_leistung, S.m.tmax[0]);
            PRUEF(S.m.tmax[0] < 105);
        }
    sim_leistung = merk;
    // Der Fühler wandert langsam weg und fällt mit und ohne Heizung gleich schnell: Die Pause entlastet ihn nicht
    for (int l = 0; l < 3; l++) {
        sim_leistung = 1 + l * .5;
        sim_neu(93, 122, 1.4);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        S.m.verlust[0] *= .55;
        sim_start(1);
        sim(300);
        S.lose_t[0] = 34;
        S.lose_tau[0] = 560;
        PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE), 600));
        sim(60);
        printf("  Drift, Leistung %.1f: höchstens %.1f °C\n", sim_leistung, S.m.tmax[0]);
        PRUEF(S.m.tmax[0] < 128);
    }
    sim_leistung = merk;
    // Reißt der Dampffühler während der Probe beim Start ab, ist das F02 und nicht „vertauscht“
    for (int k = 0; k < 100; k++) {
        sim_neu(25, 60, 1.4);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        sim_start(1);
        sim(3 + k * .1);
        S.adc_zwang[1] = 65520;
        PRUEF(SIM_BIS(alles_aus(RR_F_NTC_DAMPF), 10));
        PRUEF_GL(OR_W(KENNLINIE_BELEGT), 1);
    }
    // Kaltstart mit frühem Bezug bei starker und träger Heizung: Das Nachlaufen der vollen Leistung ist kein trockener Kessel
    sim_leistung = 2;
    for (int bezug = 5; bezug <= 25; bezug += 5)
        for (int k = 20; k <= 45; k += 5) {
            sim_neu(k, 80, 1.4);
            ee_einst(RR_E_KENNLINIE_BELEGT, 1);
            S.m.tau_heiz *= 1.5;
            S.m.tau_fuehler *= 1.5;
            sim_start(1);
            sim(10);
            S.m.hebel = true;
            sim(bezug);
            S.m.hebel = false;
            sim(150);
            PRUEF(!or_verriegelt);
        }
    sim_leistung = merk;
}

// ------------------------------------------------------------------ Tiefe Sollwerte: Kaffee 40 bis 100, Dampf 40 bis 126 °C
static void tief(double k, double d, int soll_k, int soll_d)
{
    sim_neu(k, d, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    ee_einst(RR_E_AUTO_STANDBY_MIN, 0);
    ee_einst(RR_E_SOLL_KAFFEE, soll_k * 100);
    ee_einst(RR_E_SOLL_DAMPF, soll_d * 100);
}
#define TIEF_OK(...) do { if (or_verriegelt) { printf("  Fehlalarm %08X bei %.1f/%.1f °C: ", (unsigned)or_verriegelt, tk(), td()); printf(__VA_ARGS__); printf("\n"); } PRUEF(!or_verriegelt); } while (0)

static void tief_aufheizen(void)
{
    static const int soll[][2] = {{40, 40}, {40, 126}, {60, 60}, {60, 122}, {96, 92}, {93, 105}, {98, 40}, {70, 95}, {100, 40}, {100, 122}, {100, 126}};
    for (size_t s = 0; s < sizeof soll / sizeof soll[0]; s++) {
        tief(20, 20, soll[s][0], soll[s][1]);
        sim_start(1);
        uint32_t t0 = S.jetzt;
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 1500));
        const double nach = (S.jetzt - t0) / 1000.0;
        sim(1800);
        TIEF_OK("Aufheizen auf %d/%d", soll[s][0], soll[s][1]);
        printf("  Soll %d/%d: bereit nach %.0f s, danach %.1f/%.1f °C, höchstens %.1f/%.1f °C\n", soll[s][0], soll[s][1], nach, tk(), td(), S.m.tmax[0], S.m.tmax[1]);
        PRUEF(fabs(tk() - soll[s][0]) < 1 && fabs(td() - soll[s][1]) < 2);
        PRUEF(S.m.tmax[0] < soll[s][0] + 4 * sim_leistung && S.m.tmax[1] < soll[s][1] + 4 * sim_leistung);
    }
    // Der Kaffeekessel ist beim Start schon warm genug und heizt nicht: Der Dampfkessel wartet nicht ewig auf die Probe (K4)
    static const double warm_k[][2] = {{60, 60}, {59, 60}, {57.5, 60}, {55, 60}, {41, 40}, {75, 40}, {79, 80}, {79, 40}};
    for (size_t s = 0; s < sizeof warm_k / sizeof warm_k[0]; s++) {
        tief(warm_k[s][0], 30, (int)warm_k[s][1], 122);
        sim_start(1);
        PRUEF(SIM_BIS(S.aus & OR_A_SSR_DAMPF, 90));
        TIEF_OK("Start bei %.1f °C, Soll %.0f", warm_k[s][0], warm_k[s][1]);
    }
    // Soll während der Probe heruntergestellt
    tief(50, 30, 93, 122);
    sim_start(1);
    sim(4);
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 4000), RR_OK);
    PRUEF(SIM_BIS(S.aus & OR_A_SSR_DAMPF, 90));
    // Heruntergestellt ist er zu heiß und damit nicht bereit
    tief(96, 122, 96, 122);
    sim_start(1);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 300));
    PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 6000), RR_OK);
    sim(2);
    PRUEF_GL(or_zustand, RR_Z_AUFHEIZEN);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 5400) && fabs(tk() - 60) < 2);
    TIEF_OK("96 auf 60 °C");
    // ECO: 40 K weniger als 40 °C, also gar keine Heizung. Danach geht es normal weiter
    for (int a = 500; a <= 4000; a += 3500) {
        tief(40, 40, 40, 40);
        ee_einst(RR_E_ECO_ABSENKUNG, a);
        sim_start(1);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 600));
        PRUEF_GL(befehl(RR_B_ECO, 1), RR_OK);
        PRUEF_GL(or_soll_kaffee(), 4000 - a);
        sim(7200);
        TIEF_OK("ECO, Absenkung %d", a);
        PRUEF(or_zustand == RR_Z_ECO && tk() < 41 && tk() > 19);
        PRUEF_GL(befehl(RR_B_EIN, 0), RR_OK);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 900));
        TIEF_OK("nach ECO");
    }
}

// Teewasser, dann Kaffee: Soll mitten in Bezügen um mehr als 15 K erhöht. Der Abstand kommt vom neuen Soll, nicht vom Fühler
static void tief_erhoeht(void)
{
    static const int alt[] = {40, 50, 60, 66, 75};
    for (size_t s = 0; s < sizeof alt / sizeof alt[0]; s++)
        for (int an = 10; an <= 40; an += 10)
            for (int lose = 0; lose < 2; lose++) {
                tief(alt[s], 122, alt[s], 122);
                sim_start(1);
                PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 600));
                S.m.hebel = true;
                sim(20);
                PRUEF_GL(einst(RR_E_SOLL_KAFFEE, 9600), RR_OK);
                double hoch = 0;
                if (lose) {                                 // löst sich im selben Moment
                    S.lose_t[0] = 25;
                    S.lose_tau[0] = 20;
                }
                int s1 = 0;
                for (; s1 < 1200 && !or_verriegelt; s1++) {
                    S.m.hebel = s1 % (an + 8) < an;         // die Pausen sind zu kurz, als dass sich das Wasser mischt
                    sim(1);
                    hoch = fmax(hoch, tk());
                }
                S.m.hebel = false;
                sim(60);
                hoch = fmax(hoch, tk());
                PRUEF_GL(or_verriegelt, lose ? OR_BIT32(RR_F_KEIN_ANSTIEG_KAFFEE) : 0);
                PRUEF(hoch < 115);
                if (or_verriegelt || an == 40) printf("  Kaffee-Soll %d auf 96, Bezug %d s, Fühler %s: %s nach %d s, Kessel höchstens %.1f °C\n", alt[s], an, lose ? "lose" : "heil", or_verriegelt ? "F06" : "kein Fehler", s1, hoch);
            }
}

// „Bereit“ gilt für beide Kessel (Dampf 71 °C und trotzdem „Bereit“)
static int wechsel_zaehlen(double s, double *tiefst)      // so oft verlässt er BEREIT
{
    int n = 0;
    uint8_t vor = or_zustand;
    for (int k = 0; k < s * 100; k++) {
        sim_schritt();
        n += vor == RR_Z_BEREIT && or_zustand == RR_Z_AUFHEIZEN;
        vor = or_zustand;
        if (tiefst) *tiefst = fmin(*tiefst, td());
    }
    return n;
}
static void tief_bereit(void)
{
    static const int soll[] = {40, 60, 80, 95, 100, 107, 110, 122, 126};
    for (size_t s = 0; s < sizeof soll / sizeof soll[0]; s++) {
        // Dampfkessel im Zustand BEREIT eingeschaltet
        tief(93, 30, 93, soll[s]);
        ee_einst(RR_E_DAMPF_AN, 0);
        if (soll[s] > 60) S.m.tw[1] = S.m.ts[1] = soll[s] - 40;
        else S.m.tw[1] = S.m.ts[1] = 22;
        sim_start(1);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 300));
        PRUEF_GL(einst(RR_E_DAMPF_AN, 1), RR_OK);
        sim(1);
        PRUEF_GL(or_zustand, RR_Z_AUFHEIZEN);
        // Ein Bezug geht auch dann, der Kaffeekessel behält den Vorrang
        S.m.hebel = true;
        sim(5);
        PRUEF(or_zustand == RR_Z_BEZUG && (S.aus & OR_A_PUMPE) && !or_geteilt);
        sim(15);
        S.m.hebel = false;
        sim(1);
        PRUEF_GL(or_zustand, RR_Z_AUFHEIZEN);
        int zurueck = 0, geteilt = 0, falsch = 0;           // geteilt wird nur, solange auch der Kaffeekessel über 3 K fehlt
        for (; zurueck < 6000 && or_t[0] < 9200; zurueck++) {
            sim(0.1);
            geteilt += or_geteilt;
            falsch += or_geteilt && or_t[0] >= 9000 + 20;
        }
        printf("  Dampf-Soll %d: Kaffee nach 20 s Bezug in %.0f s zurück auf 92 °C, davon %.0f s geteilt\n", soll[s], zurueck / 10.0, geteilt / 10.0);
        PRUEF(falsch == 0 && zurueck < 6000);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 1500) && td() > soll[s] - 4);
        TIEF_OK("Dampf eingeschaltet, Soll %d", soll[s]);
        // Halten, eine Kanne Milch (20 s Dampf, gemessen 3 K) und normales Nachfüllen schalten nicht um
        PRUEF_GL(wechsel_zaehlen(3600, NULL), 0);
        double t0 = td(), tiefst = 200;
        S.dampf_gs = 1.0;
        int n = wechsel_zaehlen(20, &tiefst);
        S.dampf_gs = 0;
        n += wechsel_zaehlen(300, &tiefst);
        const double dampf = t0 - tiefst;
        tiefst = 200;
        t0 = td();
        S.m.pegel = 0.95;
        const uint32_t e0 = S.evc_ms;
        n += wechsel_zaehlen(600, &tiefst);
        printf("  Dampf-Soll %d: 20 s Dampf %.1f K, Nachfüllen (%.1f s) %.1f K, %d Wechsel\n", soll[s], dampf, (S.evc_ms - e0) / 1000.0, t0 - tiefst, n);
        PRUEF(n == 0 && S.evc_ms > e0);
        TIEF_OK("Dampf und Nachfüllen, Soll %d", soll[s]);
        t0 = td();
        tiefst = 200;
        S.dampf_gs = 0.45;                                  // etwa die gemessenen 3 K in 20 s
        n = wechsel_zaehlen(20, &tiefst);
        S.dampf_gs = 0;
        S.m.pegel = 0.95;
        n += wechsel_zaehlen(600, &tiefst);
        printf("  Dampf-Soll %d: 20 s Dampf und gleich danach Nachfüllen %.1f K, %d Wechsel\n", soll[s], t0 - tiefst, n);
        PRUEF(n <= (soll[s] > 110) && or_zustand == RR_Z_BEREIT);   // heiß am Modell bis 12,7 K: kurz „Aufheizen“, dann zurück
    }
    // Soll erhöht: bis 10 K bleibt es bei „Bereit“, darüber heizt er sichtbar auf
    for (int d = 5; d <= 45; d += 40) {
        tief(93, 60, 93, 60);
        sim_start(1);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 300));
        PRUEF_GL(einst(RR_E_SOLL_DAMPF, 6000 + d * 100), RR_OK);
        sim(1);
        PRUEF_GL(or_zustand, d > 10 ? RR_Z_AUFHEIZEN : RR_Z_BEREIT);
        PRUEF(wechsel_zaehlen(3600, NULL) == 0 && or_zustand == RR_Z_BEREIT);
    }
    // Lange Dampf: einmal um, einmal zurück, kein Pendeln
    tief(93, 122, 93, 122);
    sim_start(1);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 300));
    S.dampf_gs = 1.5;
    int n = wechsel_zaehlen(120, NULL);
    S.dampf_gs = 0;
    n += wechsel_zaehlen(1200, NULL);
    PRUEF(n == 1 && or_zustand == RR_Z_BEREIT);
}

// Ab Dampf-Soll 110 °C sieht eine Sonde, die im vollen, heißen Kessel plötzlich trocken meldet, aus wie eine große Entnahme.
// Erwartet: genau die eingestellte Füllzeit, dann F12. Danach füllt nichts mehr von selbst, auch nicht nach Netz-Aus oder einer Stunde.
// Die 60 s je Stunde prüft test_entnahme(). Der Kessel läuft dabei über, das ist der Preis (LIESMICH „Überfüllung“)
static void sonde_haengt_heiss(int soll)
{
    const uint32_t voll = (uint32_t)OR_W(FUELLZEIT_MAX_S) * 1000, e0 = S.evc_ms;
    PRUEF(or_t[1] >= 10700 && or_marke_ist == OR_M_VOLL);
    S.sonde_zwang = RR_S_TROCKEN;
    PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), voll / 1000 + 10));
    const uint32_t e = S.evc_ms - e0;
    PRUEF(e >= voll - 300 && e <= voll + 200);
    printf("  Dampf-Soll %d, Sonde hängt auf trocken: F12 nach %.1f s Füllen, Kessel %.2f l, voll sind %.2f l\n", soll, e / 1000.0, S.m.pegel, S.m.pegel_voll);
    sim(0.5);                                              // im selben Takt ist die Marke noch nicht geschrieben (LIESMICH „Was bleibt“)
    for (int i = 0; i < 4; i++) {
        sim_start(1);
        sim(i == 3 ? 3700 : 20);
        PRUEF(alles_aus(RR_F_FUELLZEIT) && S.evc_ms - e0 == e);
    }
}

// Zwölf Stunden mit Nachfüllen alle 8 min und Netz-Aus alle 40 min: Füllkonto und Marke erholen sich auch bei tiefem Soll
static void tief_fuellen(void)
{
    static const int soll[] = {40, 60, 80, 95, 104, 109, 110, 122};
    for (size_t s = 0; s < sizeof soll / sizeof soll[0]; s++) {
        tief(93, soll[s], 93, soll[s]);
        sim_start(1);
        sim(60);
        const uint32_t e0 = S.evc_ms;
        int n = 0;
        for (int i = 0; i < 90 && !or_verriegelt; i++) {
            S.m.pegel = 0.95;
            sim(i % 5 == 4 ? 60 : 480);                    // Netz-Aus auch bald nach dem Füllen, der Kessel ist dann noch kälter
            n++;
            if (i % 5 == 4) sim_start(1);
        }
        printf("  Dampf-Soll %d: %d Nachfüllungen, 18 Netz-Aus, %.0f s Füllen\n", soll[s], n, (S.evc_ms - e0) / 1000.0);
        TIEF_OK("Nachfüllen bei Soll %d nach %d Mal", soll[s], n);
        PRUEF(n == 90 && S.m.pegel > 1);
        sim(600);
        if (soll[s] >= 110) {
            sonde_haengt_heiss(soll[s]);
            continue;
        }
        // Die Sonde hängt auf trocken: Nach 10 s ist Schluss, auch über Netz-Aus
        S.sonde_zwang = RR_S_TROCKEN;
        uint32_t e1 = S.evc_ms;
        PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), 20));
        sim(0.5);                                          // im selben Takt ist die Marke noch nicht geschrieben (LIESMICH „Was bleibt“)
        for (int i = 0; i < 4; i++) {
            sim_start(1);
            sim(20);
            PRUEF(alles_aus(RR_F_FUELLZEIT));
        }
        PRUEF(S.evc_ms - e1 <= 10200 && S.m.pegel < S.m.pegel_voll);
    }
    // Soll mitten im Bereich, in dem die Sonde lügt: Sie flattert dort dauernd
    for (int d = 101; d <= 109; d += 2) {
        tief(93, d, 93, d);
        sim_start(1);
        sim(5);
        S.m.pegel = 1.4;
        const uint32_t e0 = S.evc_ms;
        S.flatter_s = 7.5;
        PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), 300));
        for (int i = 0; i < 4; i++) {
            sim_start(1);
            sim(60);
        }
        PRUEF(S.evc_ms - e0 <= 20000 && S.m.pegel < S.m.pegel_voll);
    }
    // Von 60 auf 122 °C: Auf dem Weg durch 100 bis 105 °C gilt der Schutz wie nach einem Kaltstart
    for (int f = 0; f < 2; f++) {
        tief(93, 60, 93, 60);
        sim_start(1);
        sim(1200);
        PRUEF_GL(einst(RR_E_SOLL_DAMPF, 12200), RR_OK);
        PRUEF(SIM_BIS(td() > 101, 1500) && !or_verriegelt);
        const uint32_t e0 = S.evc_ms;
        if (f) S.flatter_s = 7.5;
        else S.sonde_zwang = RR_S_TROCKEN;
        PRUEF(SIM_BIS(alles_aus(RR_F_FUELLZEIT), f ? 120 : 14));
        sim(0.5);
        for (int i = 0; i < 4; i++) {
            sim_start(1);
            sim(60);
        }
        PRUEF(alles_aus(RR_F_FUELLZEIT) && S.evc_ms - e0 <= (f ? 11000 : 10200) && S.m.pegel < S.m.pegel_voll);
    }
}

static void tief_waechter(void)
{
    // Heißes Wasser zapfen und kalt nachfüllen, Dampf ziehen, Bezüge: Der Kessel fällt, der Fühler sitzt trotzdem
    static const int soll[][2] = {{93, 40}, {93, 60}, {60, 60}, {93, 75}, {93, 90}, {96, 95}, {40, 105}, {93, 110}, {93, 122}};
    for (size_t s = 0; s < sizeof soll / sizeof soll[0]; s++) {
        tief(soll[s][0], soll[s][1], soll[s][0], soll[s][1]);
        sim_start(1);
        sim(120);
        double kalt_d = 200;
        const uint32_t e0 = S.evc_ms;
        for (int i = 0; i < 24 && !or_verriegelt; i++) {
            S.dampf_gs = i & 1 ? 1.2 : 0;
            S.m.hebel = i % 3 == 0;
            for (int k = 0; k < 2500; k++) {
                if (k < 1000) S.m.pegel -= 0.00015;         // eine Teekanne: 150 ml in 10 s
                sim_schritt();
                kalt_d = fmin(kalt_d, td());
            }
            S.m.hebel = false;
            S.dampf_gs = 0;
            for (int k = 0; k < (i % 4 ? 60000 : 30000); k++) {   // öfter geht auch bei 122 °C nicht: 60 s Nachfüllen je Stunde
                sim_schritt();
                kalt_d = fmin(kalt_d, td());
            }
        }
        printf("  Zapfen bei Soll %d/%d: Dampfkessel bis %.1f °C, %.1f s Nachfüllen je Kanne\n", soll[s][0], soll[s][1], kalt_d, (S.evc_ms - e0) / 24000.0);
        TIEF_OK("Zapfen bei Soll %d/%d", soll[s][0], soll[s][1]);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 900));
    }
    // Loser Fühler, auch wenn er langsam fällt oder knapp unter dem Soll stehen bleibt: Der Kessel kommt nicht in die Nähe der Schutzgrenze
    static const int lose_soll[] = {40, 60, 80, 95, 98, 100, 105};
    for (int i = 0; i < 2; i++)
        for (size_t s = 0; s < sizeof lose_soll / sizeof lose_soll[0]; s++)
            for (int art = 0; art < 3; art++) {
                const int w = lose_soll[s] > 100 && !i ? 100 : lose_soll[s];
                tief(i ? 93 : w, i ? w : 122, i ? 93 : w, i ? w : 122);
                sim_start(1);
                sim(300);
                S.lose_t[i] = art < 2 ? 22 : w - 1;
                S.lose_tau[i] = art == 1 ? 300 : 30;
                uint32_t t0 = S.jetzt;
                PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE + i), 2400));
                const double nach = (S.jetzt - t0) / 1000.0;
                sim(60);
                printf("  Fühler %s lose bei Soll %d (%s): F0%d nach %.0f s, Kessel höchstens %.1f °C\n", i ? "Dampf " : "Kaffee", w,
                       art == 0 ? "fällt" : art == 1 ? "fällt langsam" : "steht 1 K darunter", 6 + i, nach, S.m.tmax[i]);
                PRUEF(S.m.tmax[i] < w + (i ? 38 : 20) + (sim_leistung - 1) * (i ? 38 : 20));
            }
    // Soll heruntergestellt: Der Kessel kühlt lange aus, dabei klebt kein SSR und kein Fühler hat sich gelöst
    static const int nach[][2] = {{96, 60}, {60, 122}, {45, 60}, {96, 90}, {96, 95}, {40, 40}};
    for (size_t s = 0; s < sizeof nach / sizeof nach[0]; s++)
        for (int k = 0; k < 4; k++) {
            tief(96, 122, 96, 122);
            S.kopplung = k & 1 ? 6e-4 : 0;
            if (k & 2) S.m.verlust[0] *= .55, S.m.verlust[1] = 1.58e-4;   // Dampfkessel neben 96 °C Kaffee gemessen an der Maschine: 82 auf 78 °C in 460 s
            sim_start(1);
            sim(600);
            PRUEF_GL(einst(RR_E_SOLL_KAFFEE, nach[s][0] * 100), RR_OK);
            PRUEF_GL(einst(RR_E_SOLL_DAMPF, nach[s][1] * 100), RR_OK);
            sim(4 * 3600);
            TIEF_OK("122/96 auf %d/%d, Kopplung %d, Verlust %d", nach[s][1], nach[s][0], k & 1, k >> 1);
            PRUEF(or_betrieb());
        }
    // Dasselbe, während die Heizung gerade zur Kontrolle aussetzt und der Dampfhahn offen bleibt
    tief(93, 122, 93, 122);
    sim_start(1);
    PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 300));
    S.dampf_gs = 2;
    PRUEF(SIM_BIS(or_ausgesetzt[1], 120));
    PRUEF_GL(einst(RR_E_SOLL_DAMPF, 6000), RR_OK);
    S.m.verlust[1] = 1e-3;                                 // schnell unter 90 °C
    sim(900);
    PRUEF(td() < 88);
    TIEF_OK("heruntergestellt in der Kontrollpause");
    // K2 auch bei Dampf-Soll 90 und 95 °C neben 96 °C Kaffee: klebt das SSR und hält der Siedepunkt, kommt F11
    PRUEF(haelt(99.5, 99.5, 9000, false) && haelt(99.5, 99.5, 9500, true) && haelt(99.5, 99.5, 6000, false));
    // Leerlauf neben dem heißen Dampfkessel: Der Kaffeekessel wird kaum noch oder gar nicht geheizt
    static const int leer[][2] = {{40, 122}, {60, 122}, {70, 122}, {75, 122}, {80, 122}, {60, 90}, {90, 60}};
    for (size_t s = 0; s < sizeof leer / sizeof leer[0]; s++)
        for (int k = 2; k <= 6; k += 2)
            for (int u = 20; u <= 28; u += 8) {
                tief(20, 20, leer[s][0], leer[s][1]);
                S.m.t_umg = u;
                S.kopplung = k * 1e-4;
                sim_start(1);
                sim(3 * 3600);
                TIEF_OK("Leerlauf %d/%d, Kopplung %de-4, %d °C", leer[s][0], leer[s][1], k, u);
            }
    // Vertauschte Fühler fallen auch bei tiefem Kaffee-Soll auf
    for (int k = 50; k <= 93; k += 43) {
        tief(20, 20, k, 122);
        S.tausch = true;
        sim_start(1);
        PRUEF(SIM_BIS(OR_W(KENNLINIE_BELEGT) == 0, 200));
        PRUEF(fmax(S.m.tmax[0], S.m.tmax[1]) < 20 + 15 * sim_leistung);
    }
}

static void test_tiefes_soll(void)
{
    printf("Tiefe Sollwerte: Aufheizen, Startprobe, ECO\n");
    tief_aufheizen();
    printf("Kaffee-Soll mitten in Bezügen erhöht\n");
    tief_erhoeht();
    printf("Bereit nur, wenn auch der Dampfkessel auf Temperatur ist\n");
    tief_bereit();
    printf("Tiefe Sollwerte: Nachfüllen, Füllsperre\n");
    tief_fuellen();
    printf("Tiefe Sollwerte: Wächter ohne Fehlalarm, loser Fühler, klebendes SSR\n");
    tief_waechter();
}

static void test_sicher(void)
{
    printf("Sicherheitslücken: ohne Fehlalarm, Grenzen, Reihenfolge am Display\n");
    // Heizung aus und gut isoliert: 20 W Verlust am Dampfkessel, der Kaffeekessel wird mitgewärmt. Kein klebendes SSR
    for (int k = 0; k < 3; k++) {
        warm();
        S.m.verlust[1] = k ? 3e-5 : 2.5e-4;
        S.kopplung = k == 2 ? 1e-3 : 0;
        S.m.tw[1] = S.m.ts[1] = 126;
        PRUEF(bis_bereit());
        sim(1800);                                     // Betrieb: über Soll steht die Heizung lange auf 0 %
        PRUEF(!or_verriegelt);
        PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
        sim(3 * 3600);
        PRUEF(!or_verriegelt);
        SAUBER();
    }
    // Aufheizen und sofort Standby: Das Nachlaufen der Heizung ist kein klebendes SSR, auch wenn es doppelt so lange dauert
    for (int k = 0; k < 6; k++) {
        sim_neu(80, 100, 1.4);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        S.m.tau_heiz = 20;
        S.m.tau_fuehler = 10;
        sim_start(1);
        sim(30 + 20 * k);
        PRUEF_GL(befehl(RR_B_STANDBY, 0), RR_OK);
        sim(900);
        PRUEF(!or_verriegelt);
    }
    // Lange Bezüge hintereinander, dazwischen Nachfüllen: Kein Fühler hat sich gelöst
    warm();
    PRUEF(bis_bereit());
    for (int k = 0; k < 6; k++) {
        S.m.hebel = true;
        sim(100);
        S.m.hebel = false;
        S.m.pegel = 0.9;
        sim(150);
    }
    PRUEF(!or_verriegelt && or_betrieb());
    SAUBER();
    // Kaltstart mit richtig gesteckten Fühlern: Die Probe hält nichts auf, danach heizen beide im Wechsel
    for (int k = 0; k < 4; k++) {
        static const double t[][2] = {{20, 20}, {60, 60}, {75, 95}, {30, 110}};
        sim_neu(t[k][0], t[k][1], 1.4);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        sim_start(1);
        PRUEF(SIM_BIS(S.aus & OR_A_SSR_KAFFEE, 3));
        uint32_t t0 = S.jetzt;
        PRUEF(!(S.m.ssr_wechsel[1]) && SIM_BIS(S.aus & OR_A_SSR_DAMPF, 60));
        printf("  Start bei %.0f/%.0f °C: Dampf heizt nach %.0f s mit", t[k][0], t[k][1], (S.jetzt - t0) / 1000.0);
        PRUEF(SIM_BIS(or_zustand == RR_Z_BEREIT, 1500));
        printf(", bereit nach %.0f s\n", (S.jetzt - t0) / 1000.0);
        PRUEF(!or_verriegelt && OR_W(KENNLINIE_BELEGT) == 1);
    }
    warm();                                            // warm: keine Probe
    S.m.tw[0] = S.m.ts[0] = 82;
    S.m.tw[1] = S.m.ts[1] = 100;
    sim_start(1);
    PRUEF(SIM_BIS(S.aus & OR_A_SSR_DAMPF, 6));
    // Während der Probe lange am Hebel: Der Bezug kühlt den Kaffeekessel, vertauscht ist trotzdem nichts
    sim_neu(60, 60, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    sim_start(1);
    sim(5);
    S.m.hebel = true;
    sim(100);
    S.m.hebel = false;
    sim(120);
    PRUEF(OR_W(KENNLINIE_BELEGT) == 1 && !or_verriegelt && or_stell[1] > 0);
    // Kaffeeheizung defekt: F06, nicht „vertauscht“
    sim_neu(75, 25, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.m.heizung_defekt[0] = true;
    sim_start(1);
    PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE), 130) && OR_W(KENNLINIE_BELEGT) == 1);
    // N2: Dampfheizung defekt, der Kaffeekessel braucht dauernd 28 %
    sim_neu(93, 50, 1.4);
    ee_einst(RR_E_KENNLINIE_BELEGT, 1);
    S.m.verlust[0] = 0.28 * 0.36 / 73;
    S.m.heizung_defekt[1] = true;
    sim_start(1);
    PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_DAMPF), 400));
    // Dampfheizung defekt, während der Kessel heiß ist: erst aussetzen, dann doch F07
    warm();
    PRUEF(bis_bereit());
    S.m.heizung_defekt[1] = true;
    PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_DAMPF), 1200));
    // Heizung ausgesetzt, dann ECO oder Dampf aus: Der Kessel kühlt gewollt ab, auch unter 90 °C
    for (int k = 0; k < 2; k++) {
        warm();
        PRUEF(bis_bereit());
        S.dampf_gs = 2;
        PRUEF(SIM_BIS(or_ausgesetzt[1], 120));
        S.dampf_gs = 0;
        if (k) PRUEF_GL(einst(RR_E_DAMPF_AN, 0), RR_OK);
        else PRUEF_GL(befehl(RR_B_ECO, 1), RR_OK);
        S.m.verlust[1] = 1e-3;                         // schnell unter 90 °C
        sim(400);
        PRUEF(td() < 88 && !or_verriegelt && or_betrieb());
    }
    // Fühler löst sich beim Aufheizen, beide Kessel teilen sich den Anschluss
    for (int k = 0; k < 2; k++) {
        sim_neu(81, 95, 1.4);
        ee_einst(RR_E_KENNLINIE_BELEGT, 1);
        sim_start(1);
        sim(15);
        S.lose_tau[k] = 200;
        S.lose_t[k] = 40;
        PRUEF(SIM_BIS(alles_aus(RR_F_KEIN_ANSTIEG_KAFFEE + k), 300) && S.m.tmax[0] < 105 && S.m.tmax[1] < 132);
    }
    // Grenzen im Kern: Dampf-Soll 126 °C, Aufheizraten höchstens das 1,5-Fache des Werkswerts
    warm();
    sim_start(4);
    sim(2);
    PRUEF_GL(einst(RR_E_SOLL_DAMPF, 12601), RR_GRENZE);
    PRUEF_GL(einst(RR_E_SOLL_DAMPF, 12600), RR_OK);
    PRUEF_GL(einst(RR_E_RATE_K, 496), RR_GRENZE);
    PRUEF_GL(einst(RR_E_RATE_K, 495), RR_OK);
    PRUEF_GL(einst(RR_E_RATE_D, 241), RR_GRENZE);
    PRUEF_GL(einst(RR_E_RATE_D, 240), RR_OK);
    // und mit den höchsten Raten greifen F08 bis F11 noch. Gemessen an der Maschine: 0,55 K/s allein, also mindestens Leistung 1,5
    const double merk = sim_leistung;
    sim_leistung = fmax(merk, 1.5);
    for (int k = 0; k < 4; k++) {
        kalt(1.4);
        ee_einst(RR_E_RATE_K, 495);
        ee_einst(RR_E_RATE_D, 240);
        if (k < 2) S.m.rate100[k] *= 5, S.m.tau_heiz = 2;
        else S.m.ssr_klebt[k - 2] = true;
        sim_start(k < 2 ? 1 : 4);
        PRUEF(SIM_BIS(alles_aus(RR_F_TROCKEN_KAFFEE + k), 120) && fmax(S.m.tmax[0], S.m.tmax[1]) < 60);
    }
    sim_leistung = merk;
    // F10/F11 vor allen anderen auf dem Display
    for (int k = 0; k < 2; k++) {
        anz_neu(93, 122);
        anz_start();
        or_fehler(RR_F_NTC_KAFFEE, 0);
        or_fehler((uint8_t)(RR_F_UEBERTEMP_KAFFEE + k), 0);
        sim(1);
        PRUEF_GL(D.seite, 60 + RR_F_NTC_KAFFEE);
        or_fehler((uint8_t)(RR_F_SSR_KLEBT_KAFFEE + k), 0);
        sim(1);
        PRUEF_GL(D.seite, 60 + RR_F_SSR_KLEBT_KAFFEE + k);
    }
    sim_anzeige = NULL;
}
