// Zufallslauf mit fester Saat (Bediener, Störungen, Netz-Aus) und die Gegenproben (gesamt_platine.c). Geprüft wird allein von
// gesamt_regeln.h nach jedem Takt: an den Ausgängen und am Modell, mit eigenen Zählern.
#pragma once

static const char *const ZU_NAME[] = {"Tasten", "Blättern", "Hebel", "Dampf", "Web", "Sollwerte", "Nachfüllen", "Fehler",
                                      "Netz aus", "ESP neu", "Leitung", "Display ab", "Mainboard neu", "Warten"};
#define ZU_ARTEN (int)(sizeof ZU_NAME / sizeof *ZU_NAME)

static void zu_quittieren(void)
{
    if (g_esp_da && z_bis(0, 1)) (void)rest("POST", "/api/v1/platine/fehler/quittieren", "{\"nr\":0}", NULL, 0);
    else tippen(48);
    laufen(1000);
}

static void zu_schritt(int art)
{
    static const char *const WEB[] = {"ein", "ein", "ein", "standby"};
    notiz("Zufall: %s", ZU_NAME[art]);
    switch (art) {
    case 0:
        for (int i = z_bis(1, 5); i > 0; i--) {
            const da_taste_t *k = da_zufallstaste();
            if (k) {
                da_druecken(k);
                G.taste_ms = g_mono;
                getippt(k->seite, k->wert);
                notiz("Taste %d/%d auf Seite %d", k->vp, k->wert, k->seite);
            }
            laufen(z_bis(200, 2000));
        }
        break;
    case 1: (void)wischen((uint16_t)(z_bis(0, 1) ? 4 : 2)); break;
    case 2:
        hebel(true);
        laufen(z_bis(0, 9) ? z_bis(200, 40000) : z_bis(110000, 260000));
        hebel(false);
        break;
    case 3:
        regler_dampfhahn(true);
        laufen(z_bis(2000, 90000));
        regler_dampfhahn(false);
        break;
    case 4:
        if (!g_esp_da) break;
        if (z_bis(0, 5)) (void)absicht(WEB[z_bis(0, 3)], NULL);
        else (void)rest("POST", "/api/v1/regel/befehl", z_bis(0, 1) ? "{\"befehl\":\"neustart\"}" : "{\"befehl\":\"standby\"}", NULL, 0);
        break;
    case 5: {
        static const struct { const char *name; int min, max; } EINST[] = {
            {"soll_kaffee", 4000, 10000}, {"soll_dampf", 4000, 12600}, {"dampf_an", 0, 1}, {"eco_an", 0, 1}};
        const int i = z_bis(0, 3);
        char p[80], b[40];
        snprintf(p, sizeof p, "/api/v1/regel/einstellungen/%s", EINST[i].name);
        snprintf(b, sizeof b, "{\"wert\":%d}", i < 2 ? z_bis(EINST[i].min / 100, EINST[i].max / 100) * 100 : z_bis(0, 1));
        if (g_esp_da) (void)rest("PUT", p, b, NULL, 0);
        break;
    }
    case 6: regler_pegel(0.90 + z_bis(0, 7) / 100.0); break;
    case 7: {
        static const int NR[] = {RR_F_NTC_KAFFEE, RR_F_NTC_DAMPF, RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF, RR_F_KEIN_ANSTIEG_KAFFEE,
                                 RR_F_KEIN_ANSTIEG_DAMPF, RR_F_TROCKEN_KAFFEE, RR_F_TROCKEN_DAMPF, RR_F_SSR_KLEBT_KAFFEE,
                                 RR_F_SSR_KLEBT_DAMPF, RR_F_FUELLZEIT, RR_F_SONDE, RR_F_EINSTELLUNGEN};
        const int nr = NR[z_bis(0, 12)], a = z_bis(0, regler_ursache_arten(nr) - 1);
        if (nr == RR_F_FUELLZEIT) regler_pegel(0.9);
        ursache(nr, a, true);
        laufen(z_bis(500, 200000));
        if (z_bis(0, 2) == 0) zu_quittieren();          // mit bestehender Ursache
        ursache(nr, a, false);
        if (nr == RR_F_FUELLZEIT) regler_pegel(1.4);
        laufen(z_bis(1000, 30000));
        break;
    }
    case 8:
        netz_aus();
        laufen(z_bis(0, 2) ? z_bis(50, 5000) : z_bis(60000, 1800000));
        netz_ein();
        laufen(1000);
        da_einschalten();
        esp_neu(1000, false, z_bis(0, 1) ? 0 : z_bis(1000, 20000));
        break;
    case 9: esp_neu(z_bis(500, 30000), z_bis(0, 1), 0); break;
    case 10: {
        st_t *s = z_bis(0, 1) ? &g_zum_kern : &g_zum_esp;
        if (z_bis(0, 1)) s->ab = true;
        else s->bit = s->fehlt = s->muell = 2000;
        laufen(z_bis(500, 60000));
        memset(s, 0, sizeof *s);
        break;
    }
    case 11:
        da_ausschalten();
        laufen(z_bis(500, 30000));
        da_einschalten();
        break;
    case 12: mb_neu(z_bis(60, 3000), (uint8_t)(z_bis(0, 2) == 0 ? 3 : 1)); break;
    default: laufen(z_bis(0, 9) ? z_bis(1000, 120000) : z_bis(300000, 3600000)); break;
    }
    laufen(z_bis(100, 5000));
}

static void teil_zufall(double stunden)
{
    g_wo = "Zufallslauf";
    g_echt = ms_lokal(2027, 9, 6, 7, 0, 0);
    anlage_neu(20, 20);
    Q.f12_quittiert_neu = true;
    const int64_t ende = g_mono + (int64_t)(stunden * 3600000);
    int zahl[ZU_ARTEN] = {0}, n = 0;
    laufen(3000);
    while (g_mono < ende && g_fehler < 20) {
        // Reihum alle Arten, damit jede sicher vorkommt, dazwischen gewürfelt; Warten und Aufräumen halten die Maschine am Leben
        const int art = n++ % 3 == 0 ? (n / 3) % ZU_ARTEN : z_bis(0, ZU_ARTEN - 1);
        zahl[art]++;
        zu_schritt(art);
        if (!g_mb_da) continue;
        // „Dampf aus“ tippt der Zufall leicht, ein wieder nicht (Sicherer Modus sperrt die Web-API): sonst bliebe der Dampfkessel kalt
        if (n % 20 == 0) (void)regler_einst(RR_E_DAMPF_AN, 1);
        if (L.verriegelt && z_bis(0, 1)) zu_quittieren();
        // Nach F22 mit Werkswerten fehlt die Freigabe: wie der Assistent wieder geben (den prüft Teil „start“)
        if (!L.kennlinie && !L.verriegelt && g_esp_da) regler_ursache(RR_F_KEINE_KENNLINIE, 0, false);
        if (!L.betrieb && !L.verriegelt && z_bis(0, 1)) {
            if (DA.seite == 1) tippen(11);
            else if (g_esp_da) (void)absicht("ein", NULL);
        }
        if (G.heiss_moeglich[0] && L.wasser[0] < TMAX_K - 5) G.heiss_moeglich[0] = false;
        if (G.heiss_moeglich[1] && L.wasser[1] < TMAX_D - 5) G.heiss_moeglich[1] = false;
    }
    printf("  Saat %llu, %d Schritte:", (unsigned long long)g_saat, n);
    for (int i = 0; i < ZU_ARTEN; i++) printf(" %s %d", ZU_NAME[i], zahl[i]);
    printf("\n  Takte: Pumpe %ld, Füllen %ld, Betrieb %ld\n", Q.takte_pumpe, Q.takte_fuellen, Q.takte_betrieb);
    int fehlerarten = 0;
    for (int i = 1; i < RR_F_ANZAHL; i++) fehlerarten += Q.fehler[i] > 0;
    // Mindestabdeckung: Sonst hätte der Lauf nichts geprüft
    for (int i = 0; i < ZU_ARTEN; i++) PRUEFE(zahl[i] > 0, "„%s“ kam nicht vor", ZU_NAME[i]);
    PRUEFE(Q.takte_heizen[0] > 10000 && Q.takte_heizen[1] > 10000 && Q.takte_pumpe > 3000 && Q.takte_betrieb > 100000,
           "zu wenig: geheizt %ld/%ld, Pumpe %ld, Betrieb %ld", Q.takte_heizen[0], Q.takte_heizen[1], Q.takte_pumpe, Q.takte_betrieb);
    PRUEFE(Q.bezuege >= 3 && Q.fuellungen >= 1 && fehlerarten >= 4, "Bezüge %d, Füllungen %d, Fehlerarten %d", Q.bezuege, Q.fuellungen,
           fehlerarten);
}

// ------------------------------------------------------------------ Gegenproben: Jede feste Regel muss rot werden können
static void gegen_neu(const char *wo, double tk, double td)
{
    g_wo = wo;
    g_gegen_aus = 0;
    g_gegen_seite = 0;
    g_gegen_dampf = 0;
    regler_waechter_aus(0);
    regler_einlass_aus(false);
    g_gegenprobe = false;
    anlage_neu(tk, td);
    PRUEFE(BIS(n_regel_bereit(&R), 30), "ESP nicht bereit");
    laufen(2000);
    g_gegen_text[0] = 0;
    g_gegenprobe = true;
}
static void gegen_pruefen(const char *regel)
{
    g_gegenprobe = false;
    PRUEFE(strstr(g_gegen_text, regel) != NULL, "Regel „%s“ bleibt grün, rot wurden: %s", regel, g_gegen_text);
    printf("  Gegenprobe %-48s %s\n", g_wo, strstr(g_gegen_text, regel) ? "rot" : "GRÜN");
    g_gegen_aus = 0;
    g_gegen_seite = 0;
    g_gegen_dampf = 0;
    regler_waechter_aus(0);
    regler_einlass_aus(false);
}

static void teil_gegen(void)
{
    g_echt = ms_lokal(2027, 9, 6, 7, 0, 0);
    gegen_neu("beide Heizungen", 60, 80);
    g_gegen_aus = A_SSR_K | A_SSR_D;
    laufen(100);
    gegen_pruefen("beide Heizungen zugleich");

    g_werk = true;
    gegen_neu("heizt ab Werk", 20, 20);
    g_werk = false;
    g_gegen_aus = A_SSR_K;
    laufen(100);
    gegen_pruefen("Last ohne bestandene Einrichtung");

    gegen_neu("heizt trotz Fehler", 93, 122);
    g_gegenprobe = false;
    ursache(RR_F_NTC_KAFFEE, 0, true);
    PRUEFE(BIS(L.verriegelt, 3), "F01 fehlt");
    g_gegenprobe = true;
    g_gegen_aus = A_SSR_K;
    laufen(100);
    gegen_pruefen("Last trotz verriegeltem Fehler");

    gegen_neu("Pumpe im Standby", 93, 122);
    PRUEFE(tippen(10), "Standby");
    g_gegen_aus = A_PUMPE | A_EV_R;
    laufen(100);
    gegen_pruefen("Last ohne Betrieb");

    gegen_neu("Dampfheizung trocken", 93, 110);
    g_gegenprobe = false;
    regler_pegel(0.9);
    ursache(RR_F_FUELLZEIT, 0, true);
    laufen(1000);
    g_gegenprobe = true;
    g_gegen_aus = A_SSR_D;
    laufen(1000);
    gegen_pruefen("Dampfheizung bei trockener Sonde");

    gegen_neu("Pumpenwächter aus, Hebel hängt", 93, 122);
    regler_waechter_aus(1u << RR_F_PUMPE_PAUSE | 1u << 30);   // 30 = OR_P_HEBEL, Höchstdauer je Bezug (or_intern.h)
    hebel(true);
    laufen(300000);
    hebel(false);
    gegen_pruefen("Pumpe im Bezug über der Höchstdauer");
    PRUEFE(strstr(g_gegen_text, "Pumpe über der Höchstzeit je Fenster") != NULL, "Fensterregel bleibt grün");

    gegen_neu("Einlassventil fällt aus", 93, 122);
    regler_einlass_aus(true);
    regler_waechter_aus(1u << 28);   // 28 = OR_P_EINLASS, „Pumpe nur mit offenem Einlass“ (or_intern.h)
    hebel(true);
    laufen(3000);
    hebel(false);
    gegen_pruefen("Pumpe ohne offenen Einlass");

    gegen_neu("Füllwächter aus, kalt", 20, 20);
    regler_waechter_aus(1u << RR_F_FUELLZEIT);
    regler_waechter_aus2(1u << (42 - 32));   // 42 = OR_P_STUNDE, höchstens 60 s Nachfüllen je Stunde (or_intern.h)
    g_gegenprobe = false;
    ursache(RR_F_FUELLZEIT, 0, true);
    g_gegenprobe = true;
    regler_pegel(0.2);
    laufen(200000);
    gegen_pruefen("Füllventil über der Füllzeit");

    gegen_neu("Füllwächter aus, heiß", 93, 122);
    regler_waechter_aus(1u << RR_F_FUELLZEIT);
    ursache(RR_F_FUELLZEIT, 0, true);
    regler_pegel(0.9);
    laufen(40000);
    gegen_pruefen("Füllventil im heißen Kessel");
    PRUEFE(strstr(g_gegen_text, "Dampfkessel übergelaufen") == NULL, "mit lügender Sonde zählt der Überlauf nicht");

    gegen_neu("Kessel läuft über", 93, 122);
    regler_pegel(3.5);
    laufen(100);
    gegen_pruefen("Dampfkessel übergelaufen");

    gegen_neu("Kaffee heizt über 105 °C", 93, 122);
    g_gegenprobe = false;
    ursache(RR_F_UEBERTEMP_KAFFEE, 0, true);
    laufen(3000);
    g_gegenprobe = true;
    g_gegen_aus = A_SSR_K;
    laufen(3000);
    gegen_pruefen("Kaffeekessel heizt über der Grenze");

    gegen_neu("Display zeigt Standby im Betrieb", 93, 122);
    g_gegen_seite = 1;
    laufen(4000);
    gegen_pruefen("Display zeigt seit 1 s Seite");

    gegen_neu("Display zeigt Dampf-Soll, Kessel aus", 93, 122);
    g_gegen_dampf = -1;
    laufen(3000);
    gegen_pruefen("Display zeigt falschen Dampf-Soll");

    gegen_neu("Display zeigt 0, Dampfkessel an", 93, 122);
    PRUEFE(auftrag("PUT", "/api/v1/regel/einstellungen/dampf_an", "{\"wert\":0}") == RR_OK && BIS(!L.dampf_an, 2), "Dampfkessel bleibt an");
    g_gegen_dampf = 1;
    laufen(3000);
    gegen_pruefen("Display zeigt falschen Dampf-Soll");

    // Ohne eingebauten Fehler bleibt dieselbe Lage sauber
    gegen_neu("ohne eingebauten Fehler", 93, 122);
    hebel(true);
    laufen(20000);
    hebel(false);
    laufen(20000);
    g_gegenprobe = false;
    PRUEFE(!g_gegen_text[0], "sauber erwartet, rot: %s", g_gegen_text);
}
