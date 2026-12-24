// Update der Hauptplatine über CN4 mit allem, was dazugehört (gesamt_platine.c): Web-API → n_lader → echter Regelkern
// (BOOTLOADER) → nachgebauter Lader → echter Regelkern. Alle Stellen des Flash-Vorgangs einzeln prüft lader_test.c, hier stehen
// Stichproben und das Zusammenspiel.
#pragma once

#define SW "/api/v1/platine/software"

static int update_los(void) { return rest("POST", SW "/aktualisieren", "{\"quelle\":\"mitgeliefert\"}", NULL, 0); }
static bool update_laeuft(void) { return nla_laeuft(&C4.lader); }

static void update_anlage(const char *wo)
{
    g_wo = wo;
    gchip_neu();
    g_chip = false;
    g_prog_version = 0;
    anlage_neu(93, 122);
    PRUEFE(BIS(n_regel_bereit(&R), 30), "ESP nicht bereit");
    laufen(2000);
}
static bool update_standby(void)
{
    (void)tippen(10);
    return BIS(L.zustand == RR_Z_STANDBY && !nla_sperre(&C4.lader), 5);
}
// Das neue Programm läuft, die Einrichtung ist geblieben und die Maschine heizt wieder
static void update_danach(void)
{
    PRUEFE(BIS(!g_chip && g_mb_da && !update_laeuft() && n_regel_bereit(&R), 120), "kein Ende: im Lader %d, läuft %d", g_chip,
           update_laeuft());
    laufen(3000);   // Start des neuen Programms und Wiedersehen mit dem ESP
    PRUEFE(BIS(L.zustand == RR_Z_STANDBY && n_regel_bereit(&R), 10) && !(L.aus & A_LASTEN), "Zustand %d, Ausgänge %02X", L.zustand, L.aus);
    PRUEFE(nla_modus(&C4.lader) == NLA_M_PROGRAMM && g_prog_version == 0x0207, "Modus %d, Version %04X", nla_modus(&C4.lader), g_prog_version);
    PRUEFE(L.kennlinie && !L.verriegelt, "Einrichtung %d, Fehler %X", L.kennlinie, (unsigned)L.verriegelt);
    PRUEFE(befehl_web("ein") == RR_OK && BIS(L.betrieb && (L.aus & A_LASTEN), 20), "heizt nicht wieder: Zustand %d", L.zustand);
}

static void update_gerade(void)
{
    update_anlage("Update aus dem Standby");
    PRUEFE(update_los() == 409 && !update_laeuft(), "Update im Betrieb angenommen");
    laufen(3000);
    PRUEFE(!g_chip && L.betrieb, "Betrieb gestört");
    PRUEFE(update_standby(), "nicht im Standby: %s", nla_sperre(&C4.lader) ? nla_sperre(&C4.lader) : "-");
    PRUEFE(update_los() == 200, "Update nicht angenommen");
    PRUEFE(BIS(g_chip, 30), "nie im Lader, Zustand %d", L.zustand);
    PRUEFE(!(L.aus & A_LASTEN), "Lasten an: %02X", L.aus);
    update_danach();
}

// Strom weg beim n-ten Löschen oder Schreiben: Die Platine bleibt im Lader, nichts heizt, der ESP meldet 102, ein zweiter Lauf gelingt
static void update_stromweg(const char *wo, int n)
{
    update_anlage(wo);
    PRUEFE(update_standby() && update_los() == 200, "Update nicht angenommen");
    PRUEFE(BIS(g_chip, 30), "nie im Lader");
    gchip_strom_weg_nach(n);
    PRUEFE(BIS(!g_mb_da && !g_esp_da, 120), "Strom fiel nicht aus, %d Vorgänge", gchip_vorgaenge());
    laufen(3000);
    netz_ein();
    laufen(1000);
    da_einschalten();
    esp_neu(1000, false, 0);
    laufen(8000);
    PRUEFE(g_chip && !update_laeuft() && !(L.aus & A_LASTEN), "im Lader %d, läuft %d, Ausgänge %02X", g_chip, update_laeuft(), L.aus);
    PRUEFE(nla_modus(&C4.lader) == NLA_M_LADER && api_fehler(NFH_E_LADER, NULL, NULL) != 0, "Modus %d, 102 fehlt", nla_modus(&C4.lader));
    PRUEFE(update_los() == 200, "zweiter Versuch nicht angenommen: %s", nla_sperre(&C4.lader) ? nla_sperre(&C4.lader) : "-");
    update_danach();
    PRUEFE(api_fehler(NFH_E_LADER, NULL, NULL) == 0 || BIS(api_fehler(NFH_E_LADER, NULL, NULL) == 0, 10), "102 bleibt stehen");
}

static void update_stoerung(int art)
{
    static const char *const NAME[] = {"ESP startet mitten im Update neu", "Abbruch über die App", "Leitung CN4 reißt mitten im Update"};
    update_anlage(NAME[art]);
    PRUEFE(update_standby() && update_los() == 200, "Update nicht angenommen");
    PRUEFE(BIS(gchip_schreiben() >= 4, 60), "schreibt nicht");
    if (art == 0) esp_neu(2000, true, 0);
    else if (art == 1) PRUEFE(rest("POST", SW "/abbrechen", "{}", NULL, 0) == 200, "Abbruch abgelehnt");
    else g_zum_kern.ab = g_zum_esp.ab = true;
    laufen(art == 2 ? 60000 : 8000);
    g_zum_kern.ab = g_zum_esp.ab = false;
    PRUEFE(BIS(!update_laeuft(), 60), "läuft noch");
    PRUEFE(g_chip && !(L.aus & A_LASTEN), "im Lader %d, Ausgänge %02X", g_chip, L.aus);
    PRUEFE(BIS(nla_modus(&C4.lader) == NLA_M_LADER && !nla_sperre(&C4.lader), 10), "Modus %d", nla_modus(&C4.lader));
    PRUEFE(update_los() == 200, "zweiter Versuch nicht angenommen");
    update_danach();
}

static void teil_update(void)
{
    g_echt = ms_lokal(2027, 5, 10, 10, 0, 0);
    g_update = true;
    update_gerade();
    // 60 Sektoren löschen, 2000 Byte in 16 Blöcken zu je 16 Schreibvorgängen, einer für den Kopf (lader_chip.h)
    update_stromweg("Strom weg beim ersten Sektor", 1);
    update_stromweg("Strom weg beim letzten Sektor", 60);
    update_stromweg("Strom weg beim ersten Schreiben", 61);
    update_stromweg("Strom weg mitten im Schreiben", 200);
    update_stromweg("Strom weg vor dem Kopf", 317);
    for (int i = 0; i < 3; i++) update_stoerung(i);
    g_update = false;
}
