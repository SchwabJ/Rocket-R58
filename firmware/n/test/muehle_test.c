// Host-Test der Mühlensteuerung (n_muehle.c): Automat und Nachrichten. Rückgabe 0 = alles gut.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "cJSON.h"
#include "n_muehle.h"

static int g_fehler, g_faelle;
static const char *g_fall = "";
#define PRUEFE(b)                                                                  \
    do {                                                                           \
        g_faelle++;                                                                \
        if (!(b)) {                                                                \
            g_fehler++;                                                            \
            printf("  FEHLER %s:%d [%s]: %s\n", __FILE__, __LINE__, g_fall, #b);   \
        }                                                                          \
    } while (0)

static nmu_t M;
static int64_t T;
static nmu_lage_t L;          // was die Maschine gerade sagt
static nmu_regeln_t R;
static int g_dose;            // wirklicher Zustand der nachgebauten Steckdose
static bool g_da;             // erreichbar
static int g_set, g_get;      // gesendete Anfragen
static int g_start_set;       // Schaltbefehle beim Einschwingen (das eine Aus nach dem Start im Standby)
static nmu_ergebnis_t g_art;  // Antwort, wenn nicht da

#define MIN(n) ((n) * 60000)

static void warte(int ms)
{
    for (const int64_t bis = T + ms; T < bis;) {
        T += 200;
        nmu_maschine(&M, T, &L, &R);
        const nmu_auftrag_t a = nmu_schritt(&M, T);
        if (a.tun == NMU_TUN_NICHTS) continue;
        if (a.tun == NMU_TUN_SCHALTEN) g_set++;
        else g_get++;
        if (g_da && a.tun == NMU_TUN_SCHALTEN) g_dose = a.an;
        nmu_ergebnis(&M, T, &a, g_da ? NMU_E_OK : g_art, g_dose);
    }
}

static void aufbauen(const char *fall, nmu_betrieb_t b, nmu_phase_t ph, nmu_einschalten_t e, int dose)
{
    g_fall = fall;
    nmu_init(&M);
    T = 1000;
    memset(&L, 0, sizeof L);
    L.betrieb = b;
    L.phase = ph;
    R = (nmu_regeln_t){.einschalten = e, .durchwaermen_min = 10, .aus_mit_standby = true};
    g_dose = dose;
    g_da = true;
    g_art = NMU_E_NETZ;
    g_set = g_get = 0;
}

static void start(const char *fall, nmu_betrieb_t b, nmu_phase_t ph, nmu_einschalten_t e, int dose)
{
    aufbauen(fall, b, ph, e, dose);
    warte(NMU_EINSCHWINGEN_MS + 5000);
    g_start_set = g_set;
    g_set = 0;
}

// Die Maschine wird eingeschaltet und heizt
static void ein(void)
{
    L.betrieb = NMU_B_JA;
    L.phase = NMU_P_AUFHEIZEN;
    warte(10000);
}
static void standby(void)
{
    L.betrieb = NMU_B_NEIN;
    L.phase = NMU_P_UNBEKANNT;
    warte(10000);
}

static void automat(void)
{
    start("Start im Standby: einmal aus", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_AUFGEHEIZT, 1);
    PRUEFE(g_dose == 0 && g_start_set == 1);
    g_dose = 1;   // Siri
    warte(120000);
    PRUEFE(g_dose == 1 && g_set == 0 && M.ist == 1);

    start("Wenn durchgewärmt: erst bei „bereit“, einmal je Einschalten", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_AUFGEHEIZT, 0);
    ein();
    warte(MIN(30));
    L.phase = NMU_P_GRUPPE;      // der Timer zum Durchwärmen läuft im Kern
    warte(MIN(30));
    PRUEFE(g_set == 0);
    L.phase = NMU_P_BEREIT;
    warte(5000);
    PRUEFE(g_set == 1 && g_dose == 1);
    bool an;
    nmu_quelle_t q;
    PRUEFE(nmu_geschaltet(&M, &an, &q) && an && q == NMU_Q_BEREIT);
    PRUEFE(!nmu_geschaltet(&M, &an, &q));
    nmu_hand(&M, T, false, NMU_Q_DISPLAY);
    warte(5000);
    PRUEFE(g_dose == 0);
    L.phase = NMU_P_AUFHEIZEN;   // Rückfall
    warte(60000);
    L.phase = NMU_P_BEREIT;
    warte(MIN(20));
    PRUEFE(g_dose == 0 && g_set == 2);
    g_dose = 1;
    standby();
    PRUEFE(g_dose == 0);
    ein();
    L.phase = NMU_P_BEREIT;
    warte(5000);
    PRUEFE(g_dose == 1);

    start("Dampfkessel noch kalt", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_AUFGEHEIZT, 0);
    ein();
    L.heizt = true;              // die Hauptplatine heizt noch
    L.phase = NMU_P_BEREIT;
    warte(MIN(5));
    PRUEFE(g_set == 0);
    L.heizt = false;
    warte(5000);
    PRUEFE(g_set == 1);

    start("ECO ändert nichts", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_AUFGEHEIZT, 0);
    ein();
    L.phase = NMU_P_GRUPPE;
    warte(MIN(2));
    L.eco = true;
    L.phase = NMU_P_BEREIT;
    warte(MIN(30));
    PRUEFE(g_set == 0 && g_dose == 0);
    L.eco = false;
    warte(10000);
    PRUEFE(g_set == 1 && g_dose == 1);

    // Rockets ECO nach 90 min ist ein Standby (Zustand „standby“), das Zurückkommen ein Einschalten
    start("Mit der Maschine: zurück aus dem Standby nach ECO", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_MASCHINE, 0);
    ein();
    L.betrieb = nmu_betrieb("standby");
    warte(10000);
    PRUEFE(g_dose == 0 && g_set == 2);
    L.betrieb = nmu_betrieb("aufheizen");
    warte(10000);
    PRUEFE(g_dose == 1 && g_set == 3);

    start("Mit der Maschine", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_MASCHINE, 0);
    ein();
    PRUEFE(g_dose == 1 && g_set == 1);
    nmu_hand(&M, T, false, NMU_Q_WEB);
    warte(5000);
    L.phase = NMU_P_BEREIT;
    warte(MIN(20));
    PRUEFE(g_dose == 0);

    start("Nur von Hand, Standby schaltet trotzdem aus", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_HAND, 0);
    ein();
    L.phase = NMU_P_BEREIT;
    warte(MIN(20));
    PRUEFE(g_set == 0);
    nmu_hand(&M, T, true, NMU_Q_WEB);
    warte(5000);
    standby();
    PRUEFE(g_dose == 0);

    start("Mit Standby aus: aus", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_MASCHINE, 0);
    R.aus_mit_standby = false;
    ein();
    standby();
    PRUEFE(g_dose == 1 && g_set == 1);

    start("Wunsch der Automatik gilt nicht über den Standby hinaus", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_MASCHINE, 0);
    R.aus_mit_standby = false;
    g_da = false;                // die Steckdose antwortet den ganzen Betrieb lang nicht
    ein();
    warte(MIN(30));
    PRUEFE(g_dose == 0);
    standby();
    g_set = 0;                   // der vergebliche Versuch aus dem Betrieb zählt nicht
    warte(MIN(60));
    g_da = true;
    warte(MIN(5));
    PRUEFE(g_dose == 0 && g_set == 0);
    ein();
    PRUEFE(g_dose == 1);

    start("Regel auf „aufgeheizt“ bei längst warmer Maschine", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_HAND, 0);
    ein();
    L.phase = NMU_P_BEREIT;
    warte(MIN(15));
    R.einschalten = NMU_EIN_AUFGEHEIZT;
    warte(MIN(30));
    PRUEFE(g_set == 0);

    start("Regel auf „mit der Maschine“ im Betrieb ist kein Übergang", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_HAND, 0);
    ein();
    R.einschalten = NMU_EIN_MASCHINE;
    warte(60000);
    PRUEFE(g_set == 0);

    start("Aussetzer", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_MASCHINE, 0);
    L.betrieb = NMU_B_UNBEKANNT;
    warte(60000);
    L.betrieb = NMU_B_JA;
    warte(10000);
    L.betrieb = NMU_B_NEIN;   // kürzer als NMU_STABIL_MS
    warte(1000);
    L.betrieb = NMU_B_JA;
    warte(10000);
    PRUEFE(g_set == 0);

    start("Keine Werte", NMU_B_UNBEKANNT, NMU_P_UNBEKANNT, NMU_EIN_AUFGEHEIZT, 1);
    PRUEFE(g_set == 0 && g_dose == 1);
}

static void netz(void)
{
    start("Wiederholung mit wachsendem Abstand", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT, 0);
    g_da = false;
    g_get = g_set = 0;
    nmu_hand(&M, T, true, NMU_Q_DISPLAY);
    PRUEFE(nmu_anzeige(&M, T, true) == 2);        // sofort der Wunsch
    warte(9000);
    PRUEFE(nmu_anzeige(&M, T, true) == 2);
    warte(2000);
    PRUEFE(nmu_anzeige(&M, T, true) == 3);
    PRUEFE(g_set + g_get >= 3 && g_set + g_get <= 6);
    g_get = g_set = 0;
    warte(90000);
    PRUEFE(g_set + g_get >= 2 && g_set + g_get <= 6);
    warte(NMU_HAND_MS);
    g_da = true;
    g_set = 0;
    warte(60000);
    PRUEFE(g_set == 0 && g_dose == 0);            // veralteter Handbefehl wird nicht nachgeholt
    PRUEFE(nmu_anzeige(&M, T, true) == 1 && M.erreichbar);
    PRUEFE(nmu_anzeige(&M, T, false) == 0);

    start("Automatisches Aus wird nachgeholt", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_MASCHINE, 1);
    g_da = false;
    L.betrieb = NMU_B_NEIN;
    warte(600000);
    g_da = true;
    warte(40000);
    PRUEFE(g_dose == 0);

    start("Nur der neueste Wunsch", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT, 0);
    g_da = false;
    nmu_hand(&M, T, true, NMU_Q_WEB);
    warte(3000);
    nmu_hand(&M, T, false, NMU_Q_WEB);
    g_da = true;
    g_set = 0;
    warte(40000);
    PRUEFE(g_dose == 0 && g_set == 0);            // steht schon auf aus

    start("Späte Antwort auf alten Wunsch", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT, 0);
    nmu_hand(&M, T, true, NMU_Q_WEB);
    nmu_auftrag_t a = nmu_schritt(&M, T);
    PRUEFE(a.tun == NMU_TUN_SCHALTEN && a.an);
    PRUEFE(nmu_schritt(&M, T).tun == NMU_TUN_NICHTS);   // nur einer unterwegs
    nmu_hand(&M, T, false, NMU_Q_WEB);
    nmu_ergebnis(&M, T, &a, NMU_E_OK, true);
    PRUEFE(M.offen && !M.wunsch && M.ist == 1);
    a = nmu_schritt(&M, T);
    PRUEFE(a.tun == NMU_TUN_SCHALTEN && !a.an);

    start("Erst lesen, dann schalten", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT, 0);
    nmu_neu_verbinden(&M);
    nmu_hand(&M, T, true, NMU_Q_WEB);
    a = nmu_schritt(&M, T);
    PRUEFE(a.tun == NMU_TUN_LESEN);
    nmu_ergebnis(&M, T, &a, NMU_E_FREMD, false);        // fremde Steckdose an dieser Adresse
    PRUEFE(!M.erreichbar);
    g_art = NMU_E_FREMD;
    g_da = false;
    g_set = 0;
    warte(60000);
    PRUEFE(g_set == 0);

    start("Falscher Schlüssel", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT, 0);
    g_da = false;
    g_art = NMU_E_SCHLUESSEL;
    nmu_neu_verbinden(&M);
    g_get = 0;
    warte(120000);
    PRUEFE(M.schluessel_falsch && g_get <= 5 && nmu_anzeige(&M, T, true) == 3);

    start("Ein Aussetzer beim Lesen", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT, 0);
    g_da = false;
    g_get = 0;
    for (int i = 0; i < 300 && !g_get; i++) warte(200);
    PRUEFE(M.erreichbar);
    g_da = true;
    warte(5000);
    PRUEFE(M.erreichbar && M.fehler == 0);
}

// ESP startet neu (netz_ein = mit dem Netz), die Maschine ist schon in dem Zustand
static void neustart(const char *fall, bool netz_ein, nmu_gemerkt_t g, nmu_phase_t ph, nmu_einschalten_t e)
{
    aufbauen(fall, NMU_B_JA, ph, e, 0);
    nmu_start(&M, netz_ein, g);
    PRUEFE(nmu_merken(&M) == (netz_ein ? NMU_G_NICHTS : g));
    warte(NMU_STABIL_MS + 2000);
}
static void start_des_esp(void)
{
    neustart("Netz ein, direkt in den Betrieb: Einschalten", true, NMU_G_NICHTS, NMU_P_AUFHEIZEN, NMU_EIN_MASCHINE);
    PRUEFE(g_set == 1 && g_dose == 1);
    nmu_hand(&M, T, false, NMU_Q_WEB);
    warte(60000);
    PRUEFE(g_dose == 0);

    aufbauen("Netz ein, warm: sofort", NMU_B_JA, NMU_P_BEREIT, NMU_EIN_AUFGEHEIZT, 0);
    nmu_start(&M, true, NMU_G_NICHTS);
    warte(10000);
    PRUEFE(g_set == 1 && g_dose == 1);

    neustart("Netz ein in Standby, später ein", true, NMU_G_NICHTS, NMU_P_UNBEKANNT, NMU_EIN_MASCHINE);
    standby();
    ein();
    PRUEFE(g_dose == 1);

    aufbauen("Anderer Neustart, nichts gemerkt, warm: nichts", NMU_B_JA, NMU_P_BEREIT, NMU_EIN_AUFGEHEIZT, 0);
    nmu_start(&M, false, NMU_G_NICHTS);
    warte(MIN(30));
    PRUEFE(g_set == 0 && nmu_merken(&M) == NMU_G_BEREIT);

    neustart("Anderer Neustart im Betrieb, „mit der Maschine“: nichts", false, NMU_G_NICHTS, NMU_P_AUFHEIZEN, NMU_EIN_MASCHINE);
    warte(60000);
    PRUEFE(g_set == 0);

    // Der Kern meldet nach einem Neustart bei warmem Kessel sofort „bereit“: erst nach der Zeit zum Durchwärmen
    aufbauen("Neustart während des Durchwärmens", NMU_B_JA, NMU_P_BEREIT, NMU_EIN_AUFGEHEIZT, 0);
    nmu_start(&M, false, NMU_G_WARTET);
    warte(MIN(9) + 30000);
    PRUEFE(g_set == 0);
    warte(MIN(1));
    PRUEFE(g_set == 1 && g_dose == 1);

    neustart("Neustart, noch nicht warm: erst die Zeit nach „bereit“", false, NMU_G_WARTET, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT);
    warte(MIN(15));
    L.phase = NMU_P_BEREIT;
    warte(MIN(9) + 30000);
    PRUEFE(g_set == 0);
    warte(MIN(1));
    PRUEFE(g_set == 1 && g_dose == 1);
    nmu_hand(&M, T, false, NMU_Q_WEB);
    standby();
    ein();
    L.phase = NMU_P_BEREIT;
    warte(5000);
    PRUEFE(g_dose == 1);   // nach einem Standby gilt die Sperre nicht mehr

    neustart("Neustart, war schon", false, NMU_G_BEREIT, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT);
    warte(120000);
    L.phase = NMU_P_BEREIT;
    warte(MIN(30));
    PRUEFE(g_set == 0);

    // Was Apple Home über den Endpunkt „Mühle“ sieht: nie den Wunsch, nur Bestätigtes
    g_fall = "Matter";
    nmu_init(&M);
    PRUEFE(nmu_matter(&M, 1000, false) == 0 && nmu_matter(&M, 1000, true) == 4);   // noch nie gelesen: nicht „aus“ melden
    start("Matter", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_HAND, 1);
    PRUEFE(nmu_matter(&M, T, true) == 2 && nmu_matter(&M, T, false) == 0);
    nmu_hand(&M, T, false, NMU_Q_MATTER);
    PRUEFE(nmu_anzeige(&M, T, true) == 1 && nmu_matter(&M, T, true) == 4);
    warte(1000);
    PRUEFE(g_dose == 0 && nmu_matter(&M, T, true) == 1);
    bool an = true;
    nmu_quelle_t q;
    PRUEFE(nmu_geschaltet(&M, &an, &q) && !an && q == NMU_Q_MATTER && !strcmp(nmu_quelle_text(q), "von Hand über Matter"));
    g_da = false;
    nmu_hand(&M, T, true, NMU_Q_MATTER);
    warte(NMU_ANZEIGE_MS + 1000);
    PRUEFE(nmu_matter(&M, T, true) == 3);
    warte(NMU_HAND_MS + 60000);
    g_da = true;
    warte(60000);
    PRUEFE(g_dose == 0 && nmu_matter(&M, T, true) == 1);   // verfallen: wieder der wirkliche Zustand

    g_fall = "Merken";
    start("Merken", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_AUFGEHEIZT, 0);
    PRUEFE(nmu_merken(&M) == NMU_G_NICHTS);
    ein();
    PRUEFE(nmu_merken(&M) == NMU_G_WARTET);
    g_da = false;
    L.phase = NMU_P_BEREIT;
    warte(10000);
    PRUEFE(nmu_merken(&M) == NMU_G_WARTET);   // Schaltbefehl noch nicht angekommen: nach einem Neustart noch einmal
    g_da = true;
    warte(40000);
    PRUEFE(g_dose == 1 && nmu_merken(&M) == NMU_G_BEREIT);
}

static void stille(void)
{
    start("Lange nichts gehört (kein WLAN)", NMU_B_JA, NMU_P_AUFHEIZEN, NMU_EIN_AUFGEHEIZT, 1);
    PRUEFE(nmu_anzeige(&M, T, true) == 2);
    PRUEFE(nmu_anzeige(&M, T + 60000, true) == 2);
    PRUEFE(nmu_anzeige(&M, T + NMU_ALT_MS + NMU_LESEN_MS, true) == 3);

    g_fall = "Antwort ohne uuid";
    PRUEFE(!nmu_fremd("", "abc", NMU_A_ZUSTAND) && !nmu_fremd("abc", "abc", NMU_A_ZUSTAND) && !nmu_fremd("abc", "abc", NMU_A_SETACK));
    PRUEFE(nmu_fremd("abc", "xyz", NMU_A_ZUSTAND) && nmu_fremd("abc", "xyz", NMU_A_SETACK) && nmu_fremd("abc", "xyz", NMU_A_SIGNATUR));
    PRUEFE(nmu_fremd("abc", "", NMU_A_ZUSTAND) && !nmu_fremd("abc", "", NMU_A_SETACK));
}

static void nachrichten(void)
{
    g_fall = "MD5 (RFC 1321)";
    static const char *const v[][2] = {
        {"", "d41d8cd98f00b204e9800998ecf8427e"},
        {"a", "0cc175b9c0f1b6a831c399e269772661"},
        {"abc", "900150983cd24fb0d6963f7d28e17f72"},
        {"message digest", "f96b697d7cb7938d525a2f31aaf161d0"},
        {"abcdefghijklmnopqrstuvwxyz", "c3fcd3d76192e4007dfb496cca67e13b"},
        {"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "d174ab98d277d9f5a5611c2c9f419d9f"},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890", "57edf4a22be3c955ac49da2e2107b67a"},
    };
    for (size_t i = 0; i < sizeof v / sizeof *v; i++) {
        char h[33];
        nmu_md5_hex(v[i][0], strlen(v[i][0]), h);
        PRUEFE(strcmp(h, v[i][1]) == 0);
    }

    g_fall = "Nachrichten";
    const char *id = "0123456789abcdef0123456789abcdef";
    char b[600], soll[33], text[200];
    size_t n = nmu_nachricht(b, sizeof b, "geheim", "10.0.0.7", -1, id, 1800000000);
    snprintf(text, sizeof text, "%sgeheim1800000000", id);
    nmu_md5_hex(text, strlen(text), soll);
    PRUEFE(n == strlen(b) && strstr(b, "\"method\":\"GET\"") && strstr(b, "\"namespace\":\"Appliance.System.All\""));
    PRUEFE(strstr(b, soll) && strstr(b, "\"from\":\"http://10.0.0.7/config\"") && strstr(b, "\"payload\":{}"));
    PRUEFE(strstr(b, "\"payloadVersion\":1") && strstr(b, "\"timestamp\":1800000000") && !strstr(b, "geheim"));
    n = nmu_nachricht(b, sizeof b, "geheim", "10.0.0.7", 1, id, 1800000000);
    PRUEFE(n && strstr(b, "\"method\":\"SET\"") && strstr(b, "\"namespace\":\"Appliance.Control.ToggleX\""));
    PRUEFE(strstr(b, "\"payload\":{\"togglex\":{\"channel\":0,\"onoff\":1}}"));
    n = nmu_nachricht(b, sizeof b, NULL, "10.0.0.7", -1, id, 5);
    PRUEFE(n && strstr(b, "\"sign\":\"\""));
    PRUEFE(nmu_nachricht(b, 50, "geheim", "10.0.0.7", 1, id, 5) == 0);

    nmu_antwort_t a;
    const char *fehler = "{\"header\":{\"method\":\"ERROR\",\"uuid\":\"2001abc\"},\"payload\":{\"error\":{\"code\":5001,\"detail\":\"sign error\"}}}";
    nmu_antwort(fehler, strlen(fehler), &a);
    PRUEFE(a.art == NMU_A_SIGNATUR && !strcmp(a.uuid, "2001abc"));
    const char *all = "{\"header\":{\"method\":\"GETACK\",\"uuid\":\"2001abc\"},\"payload\":{\"all\":{\"digest\":{\"togglex\":[{\"channel\":0,\"onoff\":1}]}}}}";
    nmu_antwort(all, strlen(all), &a);
    PRUEFE(a.art == NMU_A_ZUSTAND && a.an);
    const char *ack = "{\"header\":{\"method\":\"SETACK\",\"uuid\":\"2001abc\"},\"payload\":{}}";
    nmu_antwort(ack, strlen(ack), &a);
    PRUEFE(a.art == NMU_A_SETACK);
    const char *anders = "{\"header\":{\"method\":\"ERROR\"},\"payload\":{\"error\":{\"code\":5000}}}";
    nmu_antwort(anders, strlen(anders), &a);
    PRUEFE(a.art == NMU_A_FEHLER && !a.uuid[0]);
    nmu_antwort(all, 20, &a);
    PRUEFE(a.art == NMU_A_UNGUELTIG);
    nmu_antwort("{\"header\":{\"method\":\"GETACK\"},\"payload\":{}}", 43, &a);
    PRUEFE(a.art == NMU_A_UNGUELTIG);

    g_fall = "Adresse";
    const uint8_t ich[4] = {192, 0, 2, 50}, m[4] = {255, 255, 255, 0};
    uint8_t ip[4];
    PRUEFE(nmu_adresse("192.0.2.77", ich, m, ip) && ip[3] == 77);
    static const char *const nein[] = {"192.168.1.77", "192.0.2.50", "192.0.2.0", "192.0.2.255", "steckdose.local", "192.0.2",
                                       "192.0.2.256", "192.0.2.7/config", "192.0.2.7:8080", " 192.0.2.7", "", "192.0.2.0007"};
    for (size_t i = 0; i < sizeof nein / sizeof *nein; i++) PRUEFE(!nmu_adresse(nein[i], ich, m, ip));

    g_fall = "Zustände";
    PRUEFE(nmu_betrieb("standby") == NMU_B_NEIN && nmu_betrieb("fehler") == NMU_B_NEIN);
    PRUEFE(nmu_betrieb("eco") == NMU_B_JA && nmu_betrieb("bezug") == NMU_B_JA && nmu_betrieb("bereit") == NMU_B_JA &&
           nmu_betrieb("aufheizen") == NMU_B_JA);
    PRUEFE(nmu_betrieb("aus") == NMU_B_UNBEKANNT && nmu_betrieb("start") == NMU_B_UNBEKANNT &&
           nmu_betrieb("unbekannt") == NMU_B_UNBEKANNT && nmu_betrieb(NULL) == NMU_B_UNBEKANNT);
    PRUEFE(nmu_einschalten_aus_text("hand") == NMU_EIN_HAND && nmu_einschalten_aus_text("maschine") == NMU_EIN_MASCHINE &&
           nmu_einschalten_aus_text("aufgeheizt") == NMU_EIN_AUFGEHEIZT && nmu_einschalten_aus_text(NULL) == NMU_EIN_AUFGEHEIZT);
    PRUEFE(!strcmp(nmu_einschalten_text(NMU_EIN_HAND), "hand") && !strcmp(nmu_einschalten_text(NMU_EIN_MASCHINE), "maschine"));
    PRUEFE(nmu_phase("gruppe") == NMU_P_GRUPPE && nmu_phase("bereit") == NMU_P_BEREIT && nmu_phase("aufheizen") == NMU_P_AUFHEIZEN &&
           nmu_phase("aus") == NMU_P_UNBEKANNT && nmu_phase(NULL) == NMU_P_UNBEKANNT);
}

// ------------------------------------------------------------------ Steckdosen: nachgebautes Gerät mit den Beispielantworten
static struct {
    int n, status[8], post[8];
    const char *antwort[8];
    char url[8][400], benutzer[8][40], passwort[8][70];
} N;
static char Q_SET[400];

static int hole(void *ctx, const nmu_anfrage_t *q, char *antwort, size_t max, size_t *n)
{
    (void)ctx;
    const int i = N.n < 7 ? N.n : 7;
    N.n++;
    snprintf(N.url[i], sizeof N.url[i], "%s", q->url);
    snprintf(N.benutzer[i], sizeof N.benutzer[i], "%s", q->benutzer ? q->benutzer : "-");
    snprintf(N.passwort[i], sizeof N.passwort[i], "%s", q->passwort ? q->passwort : "-");
    N.post[i] = q->post;
    if (q->post) snprintf(Q_SET, sizeof Q_SET, "%.*s", (int)q->laenge, q->koerper);
    const char *a = N.antwort[i] ? N.antwort[i] : "";
    *n = strlen(a) < max ? strlen(a) : max;
    memcpy(antwort, a, *n);
    return N.status[i] ? N.status[i] : -1;
}

static void geraet(const char *a1, int s1, const char *a2, int s2)
{
    memset(&N, 0, sizeof N);
    N.antwort[0] = a1;
    N.status[0] = s1;
    N.antwort[1] = a2;
    N.status[1] = s2;
}

// shelly-api-docs.shelly.cloud: gen1/ (/shelly, /relay/0), gen2/ComponentsAndServices/Shelly und …/Switch
#define SHELLY1 "{\"type\":\"SHSW-21\",\"mac\":\"5ECF7F1632E8\",\"auth\":true,\"fw\":\"20161223-111304/master@2bc16496\"}"
#define SHELLY2 "{\"id\":\"shellypro4pm-f008d1d8b8b8\",\"mac\":\"F008D1D8B8B8\",\"gen\":2,\"auth_en\":true,\"auth_domain\":\"shellypro4pm-f008d1d8b8b8\"}"
#define RELAIS_AUS "{\"ison\":false,\"has_timer\":false,\"timer_started\":0,\"timer_duration\":0,\"timer_remaining\":0,\"source\":\"http\"}"
#define RELAIS_AN "{\"ison\":true,\"has_timer\":false,\"source\":\"http\"}"
#define STATUS2 "{\"id\":0,\"source\":\"WS_in\",\"output\":false,\"apower\":0,\"voltage\":225.9,\"temperature\":{\"tC\":53.3}}"
#define SET2 "{\"was_on\":false}"
// tasmota.github.io/docs: Commands (/cm), MQTT (RESULT), JSON-Status-Responses (StatusNET)
#define TNET "{\"StatusNET\":{\"Hostname\":\"XXX\",\"IPAddress\":\"192.168.178.40\",\"Gateway\":\"192.168.178.1\",\"Mac\":\"2C:3A:E8:11:22:33\",\"Webserver\":2}}"
#define TNET2 "{\"StatusNET\":{\"Mac\":\"AA:3A:E8:11:22:33\"}}"
#define TWARN "{\"WARNING\":\"Need user=<username>&password=<password>\"}"
#define TAN "{\"POWER\":\"ON\"}"
#define TAUS "{\"POWER\":\"OFF\"}"

static nmu_anfrage_t Q;
static char PUFFER[4096];
static char NAME[NMU_NAME_MAX];
static nmu_antwort_t A;
static nmu_ergebnis_t fuehre(const nmu_dose_t *d, int an)
{
    return nmu_dose_ausfuehren(d, an, hole, NULL, &Q, PUFFER, sizeof PUFFER, "00112233445566778899aabbccddeeff", 1700000000, &A);
}
static bool erkenne(nmu_typ_t *t, char *k)
{
    return nmu_dose_erkennen("192.168.178.40", "", true, hole, NULL, &Q, PUFFER, sizeof PUFFER, "00112233445566778899aabbccddeeff", 1700000000, t, k, NAME);
}

// shelly-homekit 2.14.3 (github.com/mongoose-os-apps/shelly-homekit, src/shelly_rpc_service.cpp): Antworten ohne WLAN-Felder
#define HKINFO "{\"device_id\":\"shelly1-C9FAE7\",\"name\":\"Wanduhr\",\"app\":\"switch1\",\"model\":\"Shelly1\",\"stock_fw_model\":\"SHSW-1\",\"auth_en\":false}"
#define HKEXT(a, b) "{\"device_id\":\"shelly1-C9FAE7\",\"name\":\"Wanduhr\",\"components\":[" \
    "{\"id\":1,\"type\":7,\"name\":\"Fühler\",\"state\":true}," \
    "{\"id\":1,\"type\":0,\"name\":\"Wanduhr\",\"svc_type\":0,\"state\":" a "}," \
    "{\"id\":2,\"type\":0,\"name\":\"Zwei\",\"state\":" b "}]}"
#define HKEXT_STECKDOSE "{\"components\":[{\"id\":1,\"type\":1,\"state\":false}]}"
#define HKEXT_SCHLOSS "{\"components\":[{\"id\":1,\"type\":2,\"state\":false},{\"id\":2,\"type\":0,\"state\":false}]}"

static void folge(int n, ...)   // Antworten der Reihe nach: Text, Status
{
    va_list v;
    va_start(v, n);
    memset(&N, 0, sizeof N);
    for (int i = 0; i < n; i++) {
        N.antwort[i] = va_arg(v, const char *);
        N.status[i] = va_arg(v, int);
    }
    va_end(v);
}

static void shelly_homekit(void)
{
    g_fall = "shelly-homekit";
    nmu_dose_t d = {.typ = NMU_T_SHELLY, .ip = "192.168.178.40", .kennung = "shelly1-C9FAE7"};
    folge(3, "Not Found", 404, HKINFO, 200, HKEXT("true", "false"), 200);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && A.art == NMU_A_ZUSTAND && A.an && !strcmp(A.uuid, d.kennung));
    PRUEFE(N.n == 3 && !strcmp(N.url[1], "http://192.168.178.40/rpc/Shelly.GetInfo") &&
           !strcmp(N.url[2], "http://192.168.178.40/rpc/Shelly.GetInfoExt"));
    bool leer = true;
    for (size_t i = 0; i < sizeof PUFFER; i++) leer = leer && !PUFFER[i];
    PRUEFE(leer);                                          // GetInfoExt nennt das WLAN: nichts bleibt liegen

    folge(5, "", 404, HKINFO, 200, HKEXT("false", "false"), 200, "null", 200, HKEXT("true", "false"), 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_OK && A.art == NMU_A_SETACK && A.an && N.n == 5);
    PRUEFE(N.post[3] && !strcmp(N.url[3], "http://192.168.178.40/rpc/Shelly.SetState") &&
           !strcmp(Q_SET, "{\"id\":1,\"type\":0,\"state\":{\"state\":true}}"));
    for (int i = 0; i < N.n; i++) PRUEFE(!strstr(N.url[i], "toggle") && !strstr(N.url[i], "relay"));

    folge(5, "", 404, HKINFO, 200, HKEXT_STECKDOSE, 200, "null\n", 200, HKEXT_STECKDOSE, 200);
    PRUEFE(fuehre(&d, 0) == NMU_E_OK && !strcmp(Q_SET, "{\"id\":1,\"type\":1,\"state\":{\"state\":false}}"));

    folge(5, "", 404, HKINFO, 200, HKEXT("false", "true"), 200, "null", 200, HKEXT("false", "true"), 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH);        // 200, aber nichts geschaltet; das zweite Relais zählt nicht
    folge(4, "", 404, HKINFO, 200, HKEXT("false", "true"), 200, "{\"error\":1}", 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH && N.n == 4);
    folge(3, "", 404, HKINFO, 200, HKEXT_SCHLOSS, 200);    // id 1 ist ein Schloss: kein Schaltbefehl, auch nicht auf id 2
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH && N.n == 3);
    folge(3, "", 404, HKINFO, 200, "{\"components\":[{", 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH && N.n == 3);
    folge(2, "", 404, "{\"device_id\":", 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH && N.n == 2);
    folge(2, "", 404, "{\"device_id\":\"x\"}", 200);       // ohne stock_fw_model ist es keines
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH && N.n == 2);
    folge(2, "", 404, "{\"device_id\":\"shelly1-ANDERE\",\"stock_fw_model\":\"SHSW-1\"}", 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_FREMD && N.n == 2);

    snprintf(d.passwort, sizeof d.passwort, "geheim");
    snprintf(d.benutzer, sizeof d.benutzer, "chef");
    folge(3, "", 404, HKINFO, 200, "", 401);
    PRUEFE(fuehre(&d, 1) == NMU_E_SCHLUESSEL && N.n == 3);
    PRUEFE(!strcmp(N.passwort[1], "-") && !strcmp(N.benutzer[2], "admin") && !strcmp(N.passwort[2], "geheim"));

    g_fall = "Erkennen mit Namen";
    nmu_typ_t t;
    char k[40];
    folge(2, "", 404, HKINFO, 200);
    PRUEFE(erkenne(&t, k) && t == NMU_T_SHELLY && !strcmp(k, "shelly1-C9FAE7") && !strcmp(NAME, "Wanduhr") && N.n == 2);
    for (int i = 0; i < N.n; i++) PRUEFE(!N.post[i] && !strcmp(N.passwort[i], "-"));
    folge(1, "{\"mac\":\"F008D1D8B8B8\",\"gen\":2,\"name\":\"Lampe\"}", 200);
    PRUEFE(erkenne(&t, k) && !strcmp(NAME, "Lampe"));
    folge(1, "{\"mac\":\"F008D1D8B8B8\",\"gen\":2,\"name\":null}", 200);
    PRUEFE(erkenne(&t, k) && !NAME[0]);
    // Lang, mit Steuerzeichen und kaputtem UTF-8: gekürzt an der Zeichengrenze, nur Gültiges
    folge(1, "{\"mac\":\"A\",\"gen\":2,\"name\":\"K\\u00fc\\nche\xff\xc3 äääääääääääääääääääääääääää\"}", 200);
    PRUEFE(erkenne(&t, k) && !strncmp(NAME, "Küche äää", strlen("Küche äää")) && strlen(NAME) < NMU_NAME_MAX);
    PRUEFE((unsigned char)NAME[strlen(NAME) - 2] == 0xC3);   // endet mit einem ganzen „ä“
}

// ------------------------------------------------------------------ Einrichten und Trefferliste
static const uint8_t NETZ_IP[4] = {192, 168, 178, 20}, NETZ_MASKE[4] = {255, 255, 255, 0};
static const char *entwirf(const char *json, nmu_dose_t *k, const nmu_fund_t *f, int n)
{
    cJSON *b = cJSON_Parse(json);
    const char *r = nmu_entwerfen(b, k, NETZ_IP, NETZ_MASKE, f, n);
    cJSON_Delete(b);
    return r;
}

static void einrichtung(void)
{
    g_fall = "Neue Adresse: Zugangsdaten weg";
    const nmu_dose_t voll = {.typ = NMU_T_SHELLY, .ip = "192.168.178.40", .schluessel = "k", .benutzer = "chef", .passwort = "geheim", .kennung = "A"};
    nmu_dose_t k = voll;
    PRUEFE(!entwirf("{\"adresse\":\"192.168.178.66\"}", &k, NULL, 0));
    PRUEFE(!strcmp(k.ip, "192.168.178.66") && !k.schluessel[0] && !k.benutzer[0] && !k.passwort[0] && !k.kennung[0]);
    k = voll;                                              // neue, mitgeschickte Daten gelten
    PRUEFE(!entwirf("{\"adresse\":\"192.168.178.66\",\"passwort\":\"neu\"}", &k, NULL, 0) && !strcmp(k.passwort, "neu") && !k.benutzer[0]);
    k = voll;                                              // erst weg, dann woanders: auch nicht
    PRUEFE(!entwirf("{\"adresse\":\"\"}", &k, NULL, 0) && !k.passwort[0] && !k.schluessel[0]);
    k = voll;                                              // „leer = bleibt“ rettet den Schlüssel nicht
    PRUEFE(!entwirf("{\"adresse\":\"192.168.178.66\",\"schluessel\":\"\"}", &k, NULL, 0) && !k.schluessel[0]);
    k = voll;
    PRUEFE(!entwirf("{\"typ\":\"shelly\",\"adresse\":\"192.168.178.40\"}", &k, NULL, 0) && !memcmp(&k, &voll, sizeof k));

    g_fall = "Einrichten";
    k = voll;
    PRUEFE(!entwirf("{\"typ\":\"meross\"}", &k, NULL, 0) && k.typ == NMU_T_MEROSS && !k.passwort[0] && !k.ip[0]);
    k = voll;
    PRUEFE(!strcmp(entwirf("{\"typ\":\"hue\"}", &k, NULL, 0), "typ"));
    PRUEFE(!strcmp(entwirf("{\"adresse\":\"8.8.8.8\"}", &k, NULL, 0), "adresse"));
    k = voll;
    PRUEFE(!strcmp(entwirf("{\"passwort\":5}", &k, NULL, 0), "zugang"));
    cJSON *b = cJSON_Parse("{\"adresse\":\"192.168.178.66\"}");
    k = voll;
    PRUEFE(!strcmp(nmu_entwerfen(b, &k, NULL, NULL, NULL, 0), "wlan"));
    cJSON_Delete(b);

    g_fall = "Kennung aus der Suche";
    // Dieselbe Adresse, aber dort meldet sich nach dem Umflashen eine neue Kennung: erneutes Speichern übernimmt sie
    const nmu_fund_t f[1] = {{.typ = NMU_T_SHELLY, .ip = "192.168.178.40", .kennung = "shelly1-NEU"}};
    k = voll;
    PRUEFE(!entwirf("{\"typ\":\"shelly\",\"adresse\":\"192.168.178.40\"}", &k, f, 1));
    PRUEFE(!strcmp(k.kennung, "shelly1-NEU") && !k.passwort[0] && !k.benutzer[0] && !k.schluessel[0]);   // anderes Gerät
    k = voll;                                              // neu mitgeschickt gilt
    PRUEFE(!entwirf("{\"typ\":\"shelly\",\"passwort\":\"neu\"}", &k, f, 1) && !strcmp(k.passwort, "neu") && !strcmp(k.kennung, "shelly1-NEU"));
    k = voll;                                              // noch keine Kennung gemerkt: nichts zu verlieren
    k.kennung[0] = 0;
    PRUEFE(!entwirf("{\"typ\":\"shelly\"}", &k, f, 1) && !strcmp(k.passwort, "geheim") && !strcmp(k.kennung, "shelly1-NEU"));

    g_fall = "Trefferliste";
    static nmu_fund_t l[NMU_FUNDE_MAX];
    int n = 0;
    PRUEFE(NMU_FUNDE_MAX >= 32);
    for (int i = 0; i < NMU_FUNDE_MAX + 5; i++) {
        nmu_fund_t neu = {.typ = NMU_T_SHELLY};
        snprintf(neu.kennung, sizeof neu.kennung, "g%d", i);
        n = nmu_fund_melden(l, n, &neu, "gemerkt");
    }
    PRUEFE(n == NMU_FUNDE_MAX && !strcmp(l[n - 1].kennung, "g31"));
    const nmu_fund_t meins = {.typ = NMU_T_SHELLY, .kennung = "gemerkt"};
    n = nmu_fund_melden(l, n, &meins, "gemerkt");           // die eingerichtete Steckdose fällt nie heraus
    PRUEFE(n == NMU_FUNDE_MAX && !strcmp(l[n - 1].kennung, "gemerkt"));
    n = nmu_fund_melden(l, n, &meins, "");
    PRUEFE(n == NMU_FUNDE_MAX);
}

static void dosen(void)
{
    nmu_typ_t t;
    char k[40];
    g_fall = "Typen";
    for (int i = 0; i < NMU_TYPEN; i++) PRUEFE(nmu_typ_aus_text(nmu_typ_text((nmu_typ_t)i), &t) && t == (nmu_typ_t)i);
    PRUEFE(!nmu_typ_aus_text("http", &t) && !nmu_typ_aus_text("hue", &t) && !nmu_typ_aus_text(NULL, &t) && !strcmp(nmu_typ_text(NMU_T_MEROSS), "meross"));

    g_fall = "Matter";
    nmu_dose_t m = {.typ = NMU_T_MATTER, .ip = "192.168.178.40"};
    PRUEFE(!nmu_dose_eingerichtet(&m));                     // eine Adresse zählt nicht, erst die Kopplung
    m = (nmu_dose_t){.typ = NMU_T_MATTER, .kennung = "0123456789ABCDEF-2"};
    PRUEFE(nmu_dose_eingerichtet(&m));
    geraet(SHELLY1, 200, RELAIS_AN, 200);
    PRUEFE(fuehre(&m, 1) == NMU_E_NETZ && fuehre(&m, -1) == NMU_E_NETZ && N.n == 0);   // keine einzige HTTP-Anfrage
    PRUEFE(!strcmp(entwirf("{\"typ\":\"matter\"}", &(nmu_dose_t){.typ = NMU_T_SHELLY}, NULL, 0), "typ"));
    PRUEFE(!strcmp(entwirf("{\"adresse\":\"192.168.178.40\"}", &(nmu_dose_t){.typ = NMU_T_MATTER, .kennung = "x"}, NULL, 0), "typ"));
    nmu_dose_t weiter = m;                                  // andere Art: von vorn, von der Kopplung bleibt nichts
    PRUEFE(!entwirf("{\"typ\":\"shelly\",\"adresse\":\"192.168.178.40\"}", &weiter, NULL, 0) && !weiter.kennung[0]);

    g_fall = "Shelly Gen1";
    nmu_dose_t d = {.typ = NMU_T_SHELLY, .ip = "192.168.178.40", .kennung = "5ECF7F1632E8"};
    PRUEFE(nmu_dose_eingerichtet(&d));
    geraet(SHELLY1, 200, RELAIS_AN, 200);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && A.art == NMU_A_ZUSTAND && A.an && !strcmp(A.uuid, "5ECF7F1632E8"));
    PRUEFE(N.n == 2 && !strcmp(N.url[0], "http://192.168.178.40/shelly") && !strcmp(N.url[1], "http://192.168.178.40/relay/0"));
    PRUEFE(!strcmp(N.benutzer[1], "-") && !N.post[1]);
    geraet(SHELLY1, 200, RELAIS_AN, 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_OK && A.art == NMU_A_SETACK && !strcmp(N.url[1], "http://192.168.178.40/relay/0?turn=on"));
    geraet(SHELLY1, 200, RELAIS_AUS, 200);
    PRUEFE(fuehre(&d, 0) == NMU_E_OK && !strcmp(N.url[1], "http://192.168.178.40/relay/0?turn=off"));
    geraet(SHELLY1, 200, RELAIS_AUS, 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH);      // hat nicht geschaltet
    snprintf(d.passwort, sizeof d.passwort, "geheim");
    geraet(SHELLY1, 200, "", 401);
    PRUEFE(fuehre(&d, -1) == NMU_E_SCHLUESSEL && !strcmp(N.benutzer[1], "admin") && !strcmp(N.passwort[1], "geheim"));
    PRUEFE(!strcmp(N.passwort[0], "-"));                 // /shelly braucht keine Anmeldung und bekommt keine
    snprintf(d.benutzer, sizeof d.benutzer, "chef");
    geraet(SHELLY1, 200, RELAIS_AUS, 200);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && !strcmp(N.benutzer[1], "chef"));

    g_fall = "Shelly Gen2";
    d = (nmu_dose_t){.typ = NMU_T_SHELLY, .ip = "192.168.178.40", .benutzer = "chef", .passwort = "geheim", .kennung = "F008D1D8B8B8"};
    geraet(SHELLY2, 200, STATUS2, 200);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && !A.an && !strcmp(N.url[1], "http://192.168.178.40/rpc/Switch.GetStatus?id=0"));
    PRUEFE(!strcmp(N.benutzer[1], "admin"));             // Gen2 kennt nur „admin“ (gen2/General/Authentication)
    geraet(SHELLY2, 200, SET2, 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_OK && A.art == NMU_A_SETACK && !strcmp(N.url[1], "http://192.168.178.40/rpc/Switch.Set?id=0&on=true"));
    geraet(SHELLY2, 200, SET2, 200);
    PRUEFE(fuehre(&d, 0) == NMU_E_OK && strstr(N.url[1], "on=false"));
    geraet(SHELLY1, 200, RELAIS_AN, 200);                // anderes Gerät an der Adresse
    PRUEFE(fuehre(&d, 1) == NMU_E_FREMD && N.n == 1);    // kein Schaltbefehl
    geraet("<html>", 200, NULL, 0);
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH && N.n == 1);
    geraet(NULL, 0, NULL, 0);
    PRUEFE(fuehre(&d, -1) == NMU_E_NETZ && N.n == 1);
    geraet("{}", 302, NULL, 0);
    PRUEFE(fuehre(&d, -1) == NMU_E_UNVERSTAENDLICH);

    g_fall = "Tasmota";
    d = (nmu_dose_t){.typ = NMU_T_TASMOTA, .ip = "192.168.178.40", .kennung = "2C:3A:E8:11:22:33"};
    geraet(TNET, 200, TAN, 200);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && A.an && !strcmp(A.uuid, d.kennung));
    PRUEFE(!strcmp(N.url[0], "http://192.168.178.40/cm?cmnd=Status%205") && !strcmp(N.url[1], "http://192.168.178.40/cm?cmnd=Power"));
    geraet(TNET, 200, TAN, 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_OK && !strcmp(N.url[1], "http://192.168.178.40/cm?cmnd=Power%20On"));
    geraet(TNET, 200, TAUS, 200);
    PRUEFE(fuehre(&d, 0) == NMU_E_OK && !strcmp(N.url[1], "http://192.168.178.40/cm?cmnd=Power%20Off"));
    geraet(TNET, 200, TAUS, 200);
    PRUEFE(fuehre(&d, 1) == NMU_E_UNVERSTAENDLICH);
    {   // Die Pause der Suche (n_muehle.h, nmu_fragen) gilt nur für Meross: Tasmota wird jedes Mal neu erkannt
        nmu_typ_t art;
        char kennung[40];
        geraet("", 404, "", 404);
        N.antwort[2] = TNET;
        N.status[2] = 200;
        PRUEFE(nmu_dose_erkennen("192.168.178.40", "", false, hole, NULL, &Q, PUFFER, sizeof PUFFER, "00112233445566778899aabbccddeeff", 1700000000,
                                 &art, kennung, NAME) && art == NMU_T_TASMOTA);
    }
    snprintf(d.passwort, sizeof d.passwort, "a b&c#%%");
    // Das Passwort steht bei Tasmota lesbar in der Adresse: Es geht erst hinaus, wenn das Gerät wie Tasmota danach fragt
    for (int i = 0; i < 2; i++) {
        folge(3, i ? "" : TWARN, i ? 401 : 200, TNET, 200, TAUS, 200);
        PRUEFE(fuehre(&d, -1) == NMU_E_OK && N.n == 3 && !strcmp(N.url[0], "http://192.168.178.40/cm?cmnd=Status%205"));
        PRUEFE(!strcmp(N.url[2], "http://192.168.178.40/cm?user=admin&password=a%20b%26c%23%25&cmnd=Power"));
        PRUEFE(!strcmp(N.benutzer[2], "-"));
    }
    geraet(TNET, 200, TAUS, 200);                        // antwortet ohne: dann bleibt es auch beim Schalten dabei
    PRUEFE(fuehre(&d, 0) == NMU_E_OK && N.n == 2 && !strstr(N.url[1], "password"));
    static const struct { const char *text; int status; } FREMD[] = {{"<html>", 200}, {"", 404}, {"{}", 200}, {"", 302}, {TNET2, 200}};
    for (size_t i = 0; i < sizeof FREMD / sizeof *FREMD; i++) {
        folge(3, FREMD[i].text, FREMD[i].status, TNET, 200, TAUS, 200);
        PRUEFE(fuehre(&d, 1) != NMU_E_OK && N.n == 1);
    }
    folge(2, TWARN, 200, TWARN, 200);
    PRUEFE(fuehre(&d, -1) == NMU_E_SCHLUESSEL);
    folge(2, "", 401, "", 401);
    PRUEFE(fuehre(&d, -1) == NMU_E_SCHLUESSEL);
    d.passwort[0] = 0;
    folge(2, TWARN, 200, TWARN, 200);
    PRUEFE(fuehre(&d, -1) == NMU_E_SCHLUESSEL && N.n == 1);

    g_fall = "Steckdose unter neuer Adresse";
    nmu_fund_t f = {.typ = NMU_T_TASMOTA, .ip = "192.168.178.41", .kennung = "2C:3A:E8:11:22:33"};
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_JA);
    snprintf(d.passwort, sizeof d.passwort, "x");
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_FRAGEN);          // eine Kennung lässt sich vortäuschen, das Passwort ginge an den Falschen
    snprintf(f.ip, sizeof f.ip, "%s", d.ip);
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_NEIN);
    snprintf(f.ip, sizeof f.ip, "192.168.178.41"), f.typ = NMU_T_SHELLY;
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_NEIN);
    f.typ = NMU_T_TASMOTA, f.kennung[0] = 'X';
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_NEIN);
    d.kennung[0] = f.kennung[0] = 0;
    PRUEFE(nmu_folgen(&d, &f) == NMU_F_NEIN);

    g_fall = "Meross hinter der Schnittstelle";
    d = (nmu_dose_t){.typ = NMU_T_MEROSS, .ip = "192.168.178.40", .schluessel = "k", .kennung = "abc"};
    geraet("{\"header\":{\"method\":\"GETACK\",\"uuid\":\"abc\"},\"payload\":{\"all\":{\"digest\":{\"togglex\":[{\"onoff\":1}]}}}}", 200, NULL, 0);
    PRUEFE(fuehre(&d, -1) == NMU_E_OK && A.an && N.n == 1 && N.post[0] && !strcmp(N.url[0], "http://192.168.178.40/config"));
    PRUEFE(Q.laenge > 0 && strstr(Q.koerper, "Appliance.System.All") && !strstr(Q.koerper, "\"k\""));
    geraet("{\"header\":{\"method\":\"ERROR\",\"uuid\":\"abc\"},\"payload\":{\"error\":{\"code\":5001}}}", 200, NULL, 0);
    PRUEFE(fuehre(&d, 1) == NMU_E_SCHLUESSEL);
    geraet("{\"header\":{\"method\":\"SETACK\"},\"payload\":{}}", 200, NULL, 0);
    PRUEFE(fuehre(&d, 1) == NMU_E_OK);
    geraet("{\"header\":{\"method\":\"SETACK\",\"uuid\":\"xyz\"},\"payload\":{}}", 200, NULL, 0);
    PRUEFE(fuehre(&d, 1) == NMU_E_FREMD);
    d.schluessel[0] = 0;
    PRUEFE(!nmu_dose_eingerichtet(&d));

    g_fall = "Erkennen";
    geraet(SHELLY2, 200, NULL, 0);
    PRUEFE(erkenne(&t, k) && t == NMU_T_SHELLY && !strcmp(k, "F008D1D8B8B8") && N.n == 1);
    folge(3, "404", 404, "404", 404, TNET, 200);
    PRUEFE(erkenne(&t, k) && t == NMU_T_TASMOTA && !strcmp(k, "2C:3A:E8:11:22:33") && N.n == 3 && !NAME[0]);
    folge(4, "", 404, "", 404, "", 404,
          "{\"header\":{\"method\":\"ERROR\",\"uuid\":\"abc\"},\"payload\":{\"error\":{\"code\":5001}}}", 200);
    PRUEFE(erkenne(&t, k) && t == NMU_T_MEROSS && !strcmp(k, "abc") && N.n == 4 && strstr(N.url[3], "/config"));
    for (int i = 0; i < N.n; i++) PRUEFE(!strcmp(N.benutzer[i], "-") && !strcmp(N.passwort[i], "-") && !strstr(N.url[i], "password"));
    geraet("<html>", 200, "<html>", 200);
    PRUEFE(!erkenne(&t, k));
    geraet(NULL, 0, NULL, 0);
    PRUEFE(!erkenne(&t, k) && N.n == 1);                 // nicht erreichbar: nicht weiter versuchen
}

// „Nur zum Mahlen“: an mit dem Schritt „Mahlen“ des geführten Ablaufs, danach und mit jedem Bezug wieder aus
static void bedarf(void)
{
    bool an;
    nmu_quelle_t q;
    start("Nur zum Mahlen", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_BEDARF, 0);
    ein();
    L.phase = NMU_P_BEREIT;
    warte(MIN(30));
    PRUEFE(g_set == 0);          // weder mit der Maschine noch durchgewärmt
    L.mahlen = true;
    warte(MIN(3));
    PRUEFE(g_set == 1 && g_dose == 1 && nmu_geschaltet(&M, &an, &q) && an && q == NMU_Q_MAHLEN);
    L.mahlen = false;
    warte(5000);
    PRUEFE(g_set == 2 && g_dose == 0 && nmu_geschaltet(&M, &an, &q) && !an && q == NMU_Q_MAHLEN);
    L.bezug = true;              // schon aus: nichts zu tun
    warte(30000);
    L.bezug = false;
    warte(5000);
    PRUEFE(g_set == 2);

    start("Nur zum Mahlen: von Hand an, mit dem Bezug aus", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_BEDARF, 0);
    ein();
    nmu_hand(&M, T, true, NMU_Q_DISPLAY);
    warte(MIN(10));
    PRUEFE(g_dose == 1 && g_set == 1);
    L.bezug = true;
    warte(5000);
    PRUEFE(g_dose == 0 && g_set == 2);
    nmu_hand(&M, T, true, NMU_Q_WEB);   // mitten im Bezug für den nächsten
    warte(30000);
    L.bezug = false;
    warte(5000);
    PRUEFE(g_dose == 1 && g_set == 3);

    start("Nur zum Mahlen: Handbefehl beim Mahlen gilt", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_BEDARF, 0);
    ein();
    L.mahlen = true;
    warte(5000);
    nmu_hand(&M, T, false, NMU_Q_DISPLAY);
    warte(30000);
    PRUEFE(g_dose == 0);
    nmu_hand(&M, T, true, NMU_Q_DISPLAY);
    warte(5000);
    L.mahlen = false;
    warte(5000);
    PRUEFE(g_dose == 1);
    standby();
    PRUEFE(g_dose == 0);

    start("Nur zum Mahlen: im Standby nichts", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_BEDARF, 0);
    L.mahlen = true;
    warte(10000);
    ein();
    PRUEFE(g_set == 0);
    L.mahlen = false;
    warte(5000);
    PRUEFE(g_set == 0);
    L.mahlen = true;
    warte(5000);
    PRUEFE(g_dose == 1);
    L.mahlen = false;            // Abbruch durch den Standby: aus, auch ohne „Mit dem Standby“
    R.aus_mit_standby = false;
    standby();
    PRUEFE(g_dose == 0);

    start("Die anderen Regeln kümmert das Mahlen nicht", NMU_B_NEIN, NMU_P_UNBEKANNT, NMU_EIN_AUFGEHEIZT, 0);
    ein();
    L.mahlen = L.bezug = true;
    warte(30000);
    L.mahlen = L.bezug = false;
    warte(5000);
    PRUEFE(g_set == 0);

    PRUEFE(nmu_einschalten_aus_text("bedarf") == NMU_EIN_BEDARF && !strcmp(nmu_einschalten_text(NMU_EIN_BEDARF), "bedarf"));
    PRUEFE(nmu_einschalten_aus_text("anders") == NMU_EIN_AUFGEHEIZT && !strcmp(nmu_einschalten_text(NMU_EIN_AUFGEHEIZT), "aufgeheizt"));
}

int main(void)
{
    automat();
    bedarf();
    netz();
    stille();
    dosen();
    shelly_homekit();
    einrichtung();
    start_des_esp();
    nachrichten();
    printf("%d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
