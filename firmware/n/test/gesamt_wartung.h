// Wartung und geführtes Rückspülen (gesamt_platine.c): echter Regelkern und or_anzeige.c, dazu der Satz mit den Seiten 35 und 36.
// Am Display getippt, am Hebel gezogen. Ohne diese Seiten im Satz (älterer Stand in B_T5_eigen) läuft der Teil nicht.
#pragma once

static void spuel_zug(int s)
{
    hebel(true);
    laufen(s * 1000);
    hebel(false);
    laufen(12000);
}

static void teil_wartung(void)
{
    bool da = false;
    for (int i = 0; i < da_tasten_n; i++) da = da || (da_tasten[i].seite == 4 && da_tasten[i].wert == 150);
    if (!da) {
        printf("  Satz ohne die Seite „Wartung“: nicht geprüft\n");
        return;
    }
    g_wo = "Geführtes Rückspülen";
    anlage_neu(94, 120);
    PRUEFE(BIS(n_regel_bereit(&R) && warm(), 2400), "nicht warm");
    laufen(5000);
    spuel_zug(27);
    spuel_zug(27);
    const int32_t gesamt = K->l.gesamt;
    PRUEFE(gesamt == 2, "%d Bezüge", (int)gesamt);
    PRUEFE(wischen(4) && tippen(150), "Menü, Wartung");
    laufen(2000);
    PRUEFE(DA.seite == 35 && da_vp(0x3100) == 3, "Seite %d, Stand %u", DA.seite, da_vp(0x3100));
    PRUEFE(tippen(157), "geführt");
    laufen(2000);
    PRUEFE(DA.seite == 36 && da_vp(0x3123) == 1 && K->l.reinigung_an, "Seite %d, Phase %u", DA.seite, da_vp(0x3123));

    hebel(true);
    laufen(3000);
    PRUEFE(DA.seite == 3 && da_vp(0x3120) == 2 && da_vp(0x3122) >= 6, "Bezugsseite %d: Uhr %u, Rest %u", DA.seite, da_vp(0x3120),
           da_vp(0x3122));
    laufen(8000);
    PRUEFE(da_vp(0x3122) == 1, "bei 0: %u", da_vp(0x3122));
    hebel(false);
    laufen(12000);
    PRUEFE(DA.seite == 36 && da_vp(0x3126) == 2, "nach Zug 1: Seite %d, Zähler %u", DA.seite, da_vp(0x3126));
    laufen(90000);
    PRUEFE(DA.seite == 36, "die Seite bleibt: %d", DA.seite);
    for (int i = 2; i <= 10; i++) spuel_zug(10);
    PRUEFE(DA.seite == 36 && da_vp(0x3129) == 3 && !K->l.reinigung_an, "fertig: Seite %d, Bohne %u", DA.seite, da_vp(0x3129));
    PRUEFE(K->l.gesamt == gesamt, "Statistik: %d", (int)K->l.gesamt);
    for (int i = 0; i < 10; i++) PRUEFE(nl_bezug_nr(&K->l, i)->klasse == NLK_REINIGUNG, "Bezug %d: Klasse %d", i, nl_bezug_nr(&K->l, i)->klasse);
    laufen(70000);                       // fertig: Ohne Taste führt das Mainboard wieder zur Hauptseite
    PRUEFE(DA.seite == 2, "nach dem Ende: Seite %d", DA.seite);
    PRUEFE(wischen(4) && tippen(150), "Menü, Wartung");
    laufen(2000);
    PRUEFE(DA.seite == 35 && da_vp(0x3100) == 1, "erledigt: Seite %d, Stand %u", DA.seite, da_vp(0x3100));
    PRUEFE(DA.seite == 35, "Wartung: %d", DA.seite);

    g_wo = "Rückspülen abgebrochen";
    PRUEFE(tippen(157), "geführt");
    laufen(2000);
    spuel_zug(10);
    PRUEFE(DA.seite == 36 && tippen(158), "zurück von Seite %d", DA.seite);
    laufen(2000);
    spuel_zug(27);
    PRUEFE(DA.seite == 2 && K->l.gesamt == gesamt + 1 && nl_bezug_nr(&K->l, 0)->klasse == NLK_BEZUG, "Seite %d, %d Bezüge", DA.seite,
           (int)K->l.gesamt);

    g_wo = "Shot bei offener Anleitung";
    PRUEFE(wischen(4) && tippen(150), "Menü, Wartung");
    laufen(2000);
    PRUEFE(tippen(157), "geführt");
    laufen(2000);
    spuel_zug(27);
    PRUEFE(DA.seite == 2 && !K->l.reinigung_an && K->l.gesamt == gesamt + 2, "Seite %d, %d Bezüge", DA.seite, (int)K->l.gesamt);
}

// Seite 50 „Vorbrühen“: Das Display wechselt selbst hin und zurück, der echte Kern muss die Seite übernehmen und die Tasten
// an den ESP weiterreichen. Ohne ESP führt er von dort auf Seite 39.
static int g_vorbr_taste;                       // letzte Taste, die der ESP von Seite 50 bekam
static void vorbr_horcher(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    (void)ctx;
    (void)ms;
    rr_anzeige_t m;
    if (typ == RR_ANZEIGE && rr_unpack_anzeige(nutz, n, &m) && m.art == RR_ANZ_TASTE && m.seite == 50) g_vorbr_taste = m.taste;
}

static void teil_vorbruehen(void)
{
    g_wo = "Vorbrühen";
    anlage_neu(94, 120);
    PRUEFE(n_regel_zusatz(&R, vorbr_horcher, NULL), "kein Platz für den Horcher");
    PRUEFE(BIS(n_regel_bereit(&R) && warm(), 2400), "nicht warm");
    laufen(5000);
    PRUEFE(wischen(4) && wischen(50), "Menü, Vorbrühen");
    laufen(5000);
    PRUEFE(DA.seite == 50, "die Seite bleibt nicht: %d", DA.seite);
    const nrg_einst_t *e = n_regel_einst(&R, RR_E_VORBRUEHEN_MS);
    const bool kann = e && e->max > e->min;
    const uint16_t vorher = da_vp(0x312B);
    PRUEFE(vorher == (kann ? (e->wert + 250) / 500 : 0), "zeigt %u", vorher);
    g_vorbr_taste = 0;
    PRUEFE(tippen(162), "Plus");
    laufen(2000);
    PRUEFE(g_vorbr_taste == 162, "beim ESP kam %d an", g_vorbr_taste);
    PRUEFE(DA.seite == 50 && da_vp(0x312B) == (kann ? vorher + 1 : 0), "Seite %d, zeigt %u", DA.seite, da_vp(0x312B));
    printf("  Vorbrühen: Hauptplatine %s\n", kann ? "kann es, Wert geschrieben" : "kann es nicht, „–“");
    PRUEFE(wischen(4), "Pfeil zurück");
    laufen(2000);
    PRUEFE(DA.seite == 4, "zurück: %d", DA.seite);
    PRUEFE(wischen(50), "noch einmal");
    laufen(70000);                              // ohne Taste führt das Mainboard wieder zur Hauptseite
    PRUEFE(DA.seite == 2, "nach der Ruhe: %d", DA.seite);
    PRUEFE(wischen(4) && wischen(50), "Menü, Vorbrühen");
    laufen(2000);
    esp_aus();
    laufen(20000);
    tippen(162);
    laufen(2000);
    PRUEFE(DA.seite == 39, "ohne ESP getippt: Seite %d", DA.seite);
}
