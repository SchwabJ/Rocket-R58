// Ein ganzer Tag an der Maschine (gesamt_platine.c): Samstag, 27.03.2027, 06:50 Uhr, bis Sonntag früh über die Umstellung auf
// Sommerzeit. Danach ein kurzes Stück über die Umstellung zurück im Oktober.
#pragma once

// Uhr am Display gegen die echte Ortszeit. Um den Minutenwechsel herum (Übertragung alle 10 min auf ganze Sekunden) eine Minute Spiel
static bool uhr_stimmt(void)
{
    const time_t s = (time_t)(g_echt / 1000);
    struct tm z;
    localtime_r(&s, &z);
    const int d = da_vp(0x101A) * 60 + da_vp(0x1019) - (100 + z.tm_hour) * 60 - (100 + z.tm_min);
    if (z.tm_sec > 2 && z.tm_sec < 58)
        return !d && da_vp(0x101B) == 100 + z.tm_mday && da_vp(0x101C) == 101 + z.tm_mon && da_vp(0x101D) == z.tm_year - 100;
    return abs(d) <= 1 || abs(d) >= 1439;
}
static void uhr_text(char *t, size_t max)
{
    const time_t s = (time_t)(g_echt / 1000);
    struct tm z;
    localtime_r(&s, &z);
    snprintf(t, max, "Display %d:%02d am %d.%d.%d, richtig %d:%02d am %d.%d.%d", da_vp(0x101A) - 100, da_vp(0x1019) - 100, da_vp(0x101B) - 100,
             da_vp(0x101C) - 100, da_vp(0x101D), z.tm_hour, z.tm_min, z.tm_mday, z.tm_mon + 1, z.tm_year - 100);
}
#define UHR()                                                                                               \
    do {                                                                                                    \
        char u_[120];                                                                                       \
        uhr_text(u_, sizeof u_);                                                                            \
        PRUEFE(uhr_stimmt(), "%s", u_);                                                                     \
    } while (0)

// Zeit vergehen lassen und jede Minute die Uhr prüfen
static void stunden(double h)
{
    for (int i = 0; i < (int)(h * 60); i++) {
        laufen(60000);
        UHR();
    }
}

static bool warm(void) { return L.zustand == RR_Z_BEREIT; }
static int64_t ms_lokal(int j, int mo, int t, int h, int mi, int s) { return nz_ms_aus_lokal(j, mo, t, h, mi, s); }
static void uhrzeit_abwarten(int h, int mi)   // bis zur nächsten so späten Ortszeit
{
    struct tm z;
    do {
        laufen(1000);
        const time_t s = (time_t)(g_echt / 1000);
        localtime_r(&s, &z);
    } while (z.tm_hour != h || z.tm_min != mi);
}

static void tag_einschalten(void)
{
    g_wo = "Einschalten";
    anlage_neu(20, 20);
    PRUEFE(BIS(DA.seite == 2 && da_vp(0x1001) == 2, 3), "Hauptseite kommt nicht, Seite %d", DA.seite);
    PRUEFE(BIS(n_regel_verbunden(&R), 3), "ESP findet das Mainboard nicht");
    PRUEFE(L.betrieb, "nach dem Einschalten nicht in Betrieb, Zustand %d", L.zustand);
    PRUEFE(BIS(uhr_stimmt(), 5), "Uhr am Display nicht gestellt");
    UHR();
    PRUEFE(da_vp(0x0082) == 0x3F00, "Helligkeit %04X", da_vp(0x0082));
    PRUEFE(BIS(n_regel_bereit(&R), 30), "ESP hat nicht alle Einstellungen gelesen (%d)", R.gelesen);

    // Beide Kessel weit unter Soll: Wechsel alle 3 s, nie zugleich
    // Bei kaltem Start heizt zuerst nur der Kaffeekessel
    g_wo = "Probe beim kalten Start";
    const int64_t t_probe = g_mono;
    PRUEFE(BIS(L.aus & A_SSR_D, 40) && g_mono - t_probe < 30000, "Dampfheizung erst nach %.1f s", (g_mono - t_probe) / 1000.0);
    g_wo = "Aufheizen";
    int wechsel = 0, dauer = 0, lang = 0, kurz = 0;
    uint8_t vor = 0;
    long an[2] = {0, 0};
    for (int i = 0; i < 12000; i++) {
        laufen(10);
        const uint8_t h = L.aus & (A_SSR_K | A_SSR_D);
        an[0] += (h & A_SSR_K) != 0;
        an[1] += (h & A_SSR_D) != 0;
        if (h && h != vor) {
            if (wechsel > 1 && dauer < 280) kurz++;
            wechsel++;
            dauer = 0;
            vor = h;
        }
        dauer += h != 0;
        if (dauer > 305) lang++;
    }
    PRUEFE(wechsel >= 38 && wechsel <= 42 && !lang && !kurz, "in 120 s %d Wechsel, %d Takte zu lang, %d zu kurz", wechsel, lang, kurz);
    PRUEFE(labs(an[0] - an[1]) < 600, "ungleich geheizt: Kaffee %ld, Dampf %ld Takte", an[0], an[1]);
    PRUEFE(L.fuehler[0] > 30 && L.fuehler[1] > 26, "nach 2 min Kaffee %.1f, Dampf %.1f °C", L.fuehler[0], L.fuehler[1]);
    PRUEFE(da_vp(0x1016) == 1, "Display zeigt nicht „heizt“");
    const int64_t t0 = g_mono;
    PRUEFE(BIS(warm(), 1800), "nach 30 min nicht warm");
    printf("  warm nach %.1f min\n", (g_mono - t0) / 60000.0 + 2);
    laufen(3000);
    PRUEFE(api_wert("zustand", "nr") == RR_Z_BEREIT, "GET /regel: Zustand %.0f", api_wert("zustand", "nr"));
    // „Bereit“ heißt im Web erst durchgewärmte Brühgruppe (n_logik.c), sie braucht länger als die Kessel
    PRUEFE(!strcmp(nk_zustand_text(K), "aufheizen") && BIS(!strcmp(nk_zustand_text(K), "bereit"), 1800), "Web zeigt „%s“", nk_zustand_text(K));
}

static int64_t g_bezug_ende;   // Hebel unten beim letzten Bezug: ab da zählt das Mainboard bis ECO und Auto-Standby

static void tag_bezug(int s)
{
    g_wo = "Bezug";
    const int vor = K->l.b_n;
    hebel(true);
    PRUEFE(BIS(DA.seite == 3, 1), "Seite %d statt Bezug", DA.seite);
    laufen(s * 500);
    PRUEFE((L.aus & A_PUMPE) && (L.aus & A_EV_R) && !(L.aus & A_EV_C), "Ausgänge im Bezug %02X", L.aus);
    PRUEFE(abs(da_vp(0x101E) - 1000 - s / 2) <= 1, "Timer %d nach %d s", da_vp(0x101E) - 1000, s / 2);
    laufen(s * 500 - 500);
    hebel(false);
    g_bezug_ende = g_mono;
    PRUEFE(BIS(!(L.aus & A_PUMPE), 0.1), "Pumpe läuft nach dem Hebel weiter");
    laufen(3000);
    PRUEFE(DA.seite == 3 && abs(da_vp(0x101E) - 1000 - s) <= 1, "Timer steht nicht: Seite %d, %d s", DA.seite, da_vp(0x101E) - 1000);
    PRUEFE(BIS(DA.seite == 2, 5), "nach dem Bezug Seite %d", DA.seite);
    char t[6000];
    PRUEFE(rest("GET", "/api/v1/bezuege", NULL, t, sizeof t) == 200 && K->l.b_n == vor + 1, "Web zählt %d Bezüge statt %d", K->l.b_n, vor + 1);
    PRUEFE(BIS(warm(), 300), "nach dem Bezug nicht wieder warm");
}

static double k_wert(int id) { return K->wert[id].art == NW_ZAHL ? K->wert[id].z : K->wert[id].art == NW_BOOL ? K->wert[id].b : NAN; }

static void tag_sollwerte(void)
{
    g_wo = "Sollwerte am Display";
    const int k = L.soll[0] / 100, d = L.soll[1] / 100;
    PRUEFE(tippen(1) && DA.seite == 5, "Kaffee antippen: Seite %d", DA.seite);
    PRUEFE(tippen(3) && tippen(3), "Taste + fehlt");
    PRUEFE(L.soll[0] == (k + 2) * 100 && da_vp(0x1103) == k + 2, "Soll %d, Display %d statt %d", L.soll[0], da_vp(0x1103), k + 2);
    PRUEFE(BIS(k_wert(RP_W_KESSEL_KAFFEE_SOLL) == k + 2, 1), "Web zeigt %.1f", k_wert(RP_W_KESSEL_KAFFEE_SOLL));
    PRUEFE(tippen(2) && DA.seite == 7, "Dampf antippen: Seite %d", DA.seite);
    PRUEFE(tippen(6), "Taste − fehlt");
    PRUEFE(L.soll[1] == (d - 1) * 100 && da_vp(0x1104) == d - 1, "Dampf-Soll %d, Display %d", L.soll[1], da_vp(0x1104));
    PRUEFE(tippen(47) && DA.seite == 2, "Zurück: Seite %d", DA.seite);

    g_wo = "Sollwerte im Web";
    char t[80];
    snprintf(t, sizeof t, "{\"wert\":%d}", (k - 1) * 100);
    PRUEFE(auftrag("PUT", "/api/v1/regel/einstellungen/soll_kaffee", t) == RR_OK, "Einstellung abgelehnt");
    PRUEFE(BIS(da_vp(0x1103) == k - 1, 1), "Display zeigt %d statt %d", da_vp(0x1103), k - 1);
    snprintf(t, sizeof t, "%d", d);
    PRUEFE(absicht("soll_dampf", t) == 202 && BIS(L.soll[1] == d * 100, 5), "Absicht Dampf-Soll: %d", L.soll[1]);
    snprintf(t, sizeof t, "%d", k);
    PRUEFE(absicht("soll_kaffee", t) == 202 && BIS(L.soll[0] == k * 100, 5), "Absicht Kaffee-Soll: %d", L.soll[0]);
    PRUEFE(BIS(da_vp(0x1103) == k && da_vp(0x1104) == d, 1), "Display zeigt %d / %d", da_vp(0x1103), da_vp(0x1104));

    g_wo = "Dampfkessel aus und an";
    PRUEFE(wischen(4) && DA.seite == 4 && tippen(1) && DA.seite == 5, "Menü, Heizkessel: Seite %d", DA.seite);
    PRUEFE(tippen(8) && DA.seite == 6 && !L.dampf_an, "Dampfkessel aus: Seite %d", DA.seite);
    PRUEFE(BIS(da_vp(0x1104) == 0, 1), "Dampfkessel aus: Display zeigt Soll %d statt 0", da_vp(0x1104));
    PRUEFE(BIS(k_wert(RP_W_KESSEL_DAMPF_AN) == 0, 2), "Web zeigt den Dampfkessel an");
    laufen(5000);
    PRUEFE(!(L.aus & A_SSR_D), "Dampfkessel heizt trotz „aus“");
    PRUEFE(tippen(8) && DA.seite == 5 && L.dampf_an, "Dampfkessel an: Seite %d", DA.seite);
    PRUEFE(BIS(da_vp(0x1104) == d, 1), "Dampfkessel an: Display zeigt Soll %d statt %d", da_vp(0x1104), d);
    PRUEFE(tippen(47) && DA.seite == 4 && wischen(2) && DA.seite == 2, "zurück: Seite %d", DA.seite);
}

static void tag_eco(void)
{
    g_wo = "Eco";
    PRUEFE(wischen(4) && tippen(9) && L.eco && da_vp(0x1101) == 1, "Eco am Display: %d", L.eco);
    PRUEFE(BIS(k_wert(RP_W_ECO_EINSTELLUNG) == 1, 10), "Web zeigt Eco aus");
    PRUEFE(wischen(2), "zurück zur Hauptseite");
    // ECO wie Rocket (gesamtpaket.md „ECO auf der Originalplatine“, or_einst.c ECO_WERK_MIN): 90 min nach dem letzten
    // Bezug Standby, geweckt durch Hebel hoch und runter, ohne Kaffee
    tag_bezug(25);
    g_wo = "Eco";
    laufen(g_bezug_ende + 89 * 60000 - g_mono);
    PRUEFE(L.betrieb, "nach 89 min schon aus, Zustand %d", L.zustand);
    PRUEFE(BIS(L.zustand == RR_Z_STANDBY, 70), "nach 90 min nicht im Standby, Zustand %d", L.zustand);
    PRUEFE(g_mono - g_bezug_ende >= 90 * 60000 - 2000, "Standby schon nach %lld s", (long long)((g_mono - g_bezug_ende) / 1000));
    laufen(2000);
    PRUEFE(DA.seite == 1 && !strcmp(nk_zustand_text(K), "standby") && !(L.aus & A_LASTEN), "Eco: Seite %d, Web „%s“", DA.seite,
           nk_zustand_text(K));
    laufen(20 * 60000);
    PRUEFE(!(L.aus & A_LASTEN) && L.fuehler[0] < L.soll[0] / 100.0 - 8, "Kaffeekessel sinkt in Eco nicht ab: %.1f °C", L.fuehler[0]);
    hebel(true);
    laufen(2000);
    PRUEFE(L.zustand == RR_Z_STANDBY && !(L.aus & A_LASTEN), "Hebel hoch: Zustand %d, Ausgänge %02X", L.zustand, L.aus);
    hebel(false);
    PRUEFE(BIS(L.betrieb && DA.seite == 2, 3), "Hebel hoch und runter weckt nicht: Zustand %d, Seite %d", L.zustand, DA.seite);
    PRUEFE(!(L.aus & A_PUMPE), "das Wecken pumpt");
    PRUEFE(BIS(warm(), 900), "nach Eco nicht warm");
    g_wo = "Eco im Web aus";
    PRUEFE(absicht("eco", "false") == 202 && BIS(!L.eco && da_vp(0x1101) == 0, 6), "Eco bleibt an");
}

static void tag_ein_aus(void)
{
    char g[280];
    g_wo = "Standby am Display";
    PRUEFE(tippen(10) && DA.seite == 1 && L.zustand == RR_Z_STANDBY && !(L.aus & A_LASTEN), "Seite %d, Zustand %d", DA.seite, L.zustand);
    PRUEFE(da_vp(0x0082) == 0x0900, "Standby nicht abgedunkelt: %04X", da_vp(0x0082));
    PRUEFE(BIS(!strcmp(nk_zustand_text(K), "standby"), 1), "Web zeigt „%s“", nk_zustand_text(K));
    hebel(true);
    laufen(2000);
    PRUEFE(!(L.aus & A_LASTEN), "Hebel schaltet im Standby Lasten");
    hebel(false);
    laufen(1000);
    PRUEFE(L.zustand == RR_Z_STANDBY, "der Hebel weckt aus dem Standby von Hand, Zustand %d", L.zustand);
    g_wo = "Ein am Display";
    PRUEFE(tippen(11) && DA.seite == 2 && L.betrieb, "Seite %d, Zustand %d", DA.seite, L.zustand);
    g_wo = "Standby und Ein im Web";
    PRUEFE(absicht("standby", NULL) == 202 && BIS(L.zustand == RR_Z_STANDBY && DA.seite == 1, 3), "Zustand %d, Seite %d", L.zustand, DA.seite);
    laufen(3000);
    PRUEFE(absicht("ein", NULL) == 202 && BIS(L.betrieb && DA.seite == 2, 3), "Zustand %d, Seite %d", L.zustand, DA.seite);
    laufen(3000);
    g_wo = "Standby und Ein über Matter";
    int e = n_kern_matter_befehl(K, 4, false, g, sizeof g);
    PRUEFE(e == 202 && BIS(L.zustand == RR_Z_STANDBY && DA.seite == 1, 3), "Matter Aus: %d %s", e, g);
    laufen(3000);
    e = n_kern_matter_befehl(K, 4, true, g, sizeof g);
    PRUEFE(e == 202 && BIS(L.betrieb && DA.seite == 2, 3), "Matter Ein: %d %s", e, g);
    PRUEFE(BIS(warm(), 1800), "danach nicht warm");
}

static void tag_plan(int h, int mi)   // Zeitplan im ESP: schaltet zur Ortszeit
{
    char b[200], t[600];
    snprintf(b, sizeof b, "{\"plaene\":[{\"tage\":[1,2,3,4,5,6,7],\"art\":\"ein_um\",\"zeit\":\"%02d:%02d\"}]}", h, mi);
    PRUEFE(rest("PUT", "/api/v1/plaene", b, t, sizeof t) == 200, "PUT /plaene: %s", t);
}

static void teil_tag(void)
{
    g_echt = ms_lokal(2027, 3, 27, 6, 50, 0);
    tag_einschalten();
    for (int i = 0; i < 3; i++) tag_bezug(24 + 4 * i);
    UHR();
    tag_sollwerte();
    PRUEFE(BIS(warm(), 900), "mit den Sollwerten nicht warm");
    tag_bezug(30);
    g_wo = "Dampf und Nachfüllen";
    regler_dampfhahn(true);
    laufen(90000);
    regler_dampfhahn(false);
    const int vor = Q.fuellungen;
    regler_pegel(0.97);              // unter der Sonde: der Kern füllt nach
    PRUEFE(BIS(Q.fuellungen == vor + 1, 10), "Kessel wird nicht nachgefüllt");
    PRUEFE(BIS(!(L.aus & A_EV_C), 6) && L.pegel > 1.0 && L.pegel < 1.2, "Nachfüllen endet nicht rechtzeitig: %.2f l", L.pegel);
    PRUEFE(BIS(warm(), 900), "nach dem Dampfbezug nicht warm");
    tag_ein_aus();
    tag_eco();
    g_wo = "Auto-Standby";
    tag_bezug(25);
    g_wo = "Auto-Standby";
    laufen(95 * 60000);
    PRUEFE(L.betrieb, "Eco ist aus und die Maschine trotzdem nach 90 min weg, Zustand %d", L.zustand);
    PRUEFE(BIS(L.zustand == RR_Z_STANDBY, 26 * 60), "nach 120 min nicht im Standby");
    PRUEFE(L.zustand == RR_Z_STANDBY && BIS(DA.seite == 1, 1), "Seite %d", DA.seite);

    g_wo = "Nachmittag";
    uhrzeit_abwarten(15, 0);
    PRUEFE(tippen(11) && L.betrieb, "Ein am Nachmittag: Zustand %d", L.zustand);
    PRUEFE(BIS(warm(), 1800), "nachmittags nicht warm");
    tag_bezug(27);
    tag_bezug(29);
    PRUEFE(tippen(10) && L.zustand == RR_Z_STANDBY, "Standby am Abend");
    stunden(0.5);

    g_wo = "Zeitumstellung im März";
    tag_plan(6, 30);
    uhrzeit_abwarten(1, 58);
    for (int i = 0; i < 6; i++) {    // 01:58, 01:59, 03:00 …
        laufen(60000);
        UHR();
    }
    uhrzeit_abwarten(6, 25);
    PRUEFE(L.zustand == RR_Z_STANDBY && !(L.aus & A_LASTEN), "nachts nicht im Standby");
    g_wo = "Zeitplan am Morgen";
    laufen(4 * 60000);
    PRUEFE(L.zustand == RR_Z_STANDBY, "der Plan schaltet zu früh");
    PRUEFE(BIS(L.betrieb, 120) && BIS(DA.seite == 2, 1), "der Plan um 6:30 Sommerzeit schaltet nicht ein");
    UHR();

    g_wo = "Zeitumstellung im Oktober";
    g_echt = ms_lokal(2027, 10, 31, 1, 0, 0) + 3600000 + 57 * 60000;   // 02:57 Sommerzeit
    anlage_neu(60, 80);
    PRUEFE(BIS(uhr_stimmt(), 6), "Uhr nicht gestellt");
    for (int i = 0; i < 6; i++) {
        laufen(60000);
        UHR();
    }
}
