// Host-Test: geführter Kaffee nach Brew Ratio (n_brauen.c)
#include <stdio.h>
#include <string.h>

#include "n_brauen.h"

static int fehler, pruefungen;
#define PRUEFE(x, ...)                                          \
    do {                                                        \
        pruefungen++;                                           \
        if (!(x)) {                                             \
            fehler++;                                           \
            printf("FEHLER %s:%d: %s ", __FILE__, __LINE__, #x); \
            printf("" __VA_ARGS__);                             \
            printf("\n");                                       \
        }                                                       \
    } while (0)

static nbr_siebe_t drei(void)
{
    nbr_siebe_t l = {0};
    nbr_sieb_setzen(&l, 0, "1er Auslauf", 57000);
    nbr_sieb_setzen(&l, 0, "2er Auslauf", 60000);
    nbr_sieb_setzen(&l, 0, "Bodenlos", 48000);
    return l;
}

static void liste(void)
{
    nbr_siebe_t l = {0};
    PRUEFE(nbr_sieb(&l, 1) < 0 && nbr_siebe_ok(&l));
    PRUEFE(nbr_sieb_setzen(&l, 0, "1er Auslauf", 57000) == 1 && nbr_sieb_setzen(&l, 0, "2er Auslauf", 60000) == 2 && l.n == 2);
    PRUEFE(nbr_sieb_setzen(&l, 1, "Einer", 57100) == 1 && l.n == 2 && !strcmp(l.s[0].name, "Einer") && l.s[0].leer_cg == 57100, "umbenannt, nicht neu");
    PRUEFE(nbr_sieb_setzen(&l, 9, "Weg", 57100) == 0 && l.n == 2, "gibt es nicht");
    PRUEFE(nbr_sieb_loeschen(&l, 1) && !nbr_sieb_loeschen(&l, 1) && l.n == 1 && nbr_sieb(&l, 2) == 0);
    PRUEFE(nbr_sieb_setzen(&l, 0, "Neu", 50000) == 3, "eine gelöschte id kommt nicht wieder, solange eine höhere da ist");
    PRUEFE(nbr_sieb_setzen(&l, 0, "", 50000) == 0 && nbr_sieb_setzen(&l, 0, "x", 4999) == 0 && nbr_sieb_setzen(&l, 0, "x", 200001) == 0 && l.n == 2);
    while (l.n < NBR_SIEBE) PRUEFE(nbr_sieb_setzen(&l, 0, "x", 50000));
    PRUEFE(!nbr_sieb_setzen(&l, 0, "x", 50000) && l.n == NBR_SIEBE, "voll");
    PRUEFE(nbr_siebe_ok(&l));
    nbr_siebe_t k = l;
    k.n = NBR_SIEBE + 1;
    PRUEFE(!nbr_siebe_ok(&k));
    k = l, k.s[2].leer_cg = 0;
    PRUEFE(!nbr_siebe_ok(&k));
    k = l, k.s[2].id = k.s[1].id;
    PRUEFE(!nbr_siebe_ok(&k), "doppelt");
    k = l, memset(k.s[0].name, 'a', sizeof k.s[0].name);
    PRUEFE(!nbr_siebe_ok(&k), "Name ohne Ende");
}

static void namen(void)
{
    PRUEFE(nbr_name_ok("Bodenlos") && nbr_name_ok("Siebträger 2") && nbr_name_ok("ääääääääääääääää"), "16 Zeichen, nicht Byte");
    PRUEFE(!nbr_name_ok("") && !nbr_name_ok(NULL) && !nbr_name_ok("12345678901234567") && !nbr_name_ok("a\nb") && !nbr_name_ok("a\x7f"));
}

// Seite „Dosis“: Der leere steht auf der Waage, seinen Namen kennt das Display nicht
static void merken(void)
{
    nbr_siebe_t l = {0};
    PRUEFE(nbr_leer_merken(&l, 0, 60000, "Siebträger") && l.n == 1 && !strcmp(l.s[0].name, "Siebträger"));
    PRUEFE(nbr_leer_merken(&l, 0, 60350, "Siebträger") && l.n == 1 && l.s[0].leer_cg == 60350, "derselbe, etwas nasser");
    PRUEFE(nbr_leer_merken(&l, 0, 48000, "Siebträger") && l.n == 2 && !strcmp(l.s[1].name, "Siebträger 2"), "ein anderer");
    PRUEFE(nbr_leer_merken(&l, 1, 57000, "Siebträger") && l.n == 2 && l.s[0].leer_cg == 57000, "das Rezept nennt ihn");
    PRUEFE(!nbr_leer_merken(&l, 1, 100, "Siebträger") && l.s[0].leer_cg == 57000);
    for (int i = 0; i < 4; i++) PRUEFE(nbr_leer_merken(&l, 0, 80000 + 10000 * i, "Siebträger"));
    PRUEFE(l.n == NBR_SIEBE && !nbr_leer_merken(&l, 0, 190000, "Siebträger") && nbr_siebe_ok(&l), "voll");
}

static void deuten(void)
{
    const nbr_siebe_t l = drei(), keine = {0};
#define DEUTUNG(w, cg, a, p) do { const nbr_deutung_t d = nbr_deuten(&l, w, cg, 180); PRUEFE(d.art == (a) && d.i == (p), "%d g: %d/%d", (cg) / 100, d.art, d.i); } while (0)
    DEUTUNG(0, 60000, NBR_D_LEER, 1);
    DEUTUNG(0, 60400, NBR_D_LEER, 1);
    DEUTUNG(0, 48300, NBR_D_LEER, 2);
    DEUTUNG(0, 49800, NBR_D_VOLL, 2);
    DEUTUNG(0, 61750, NBR_D_VOLL, 1);
    DEUTUNG(2, 61750, NBR_D_VOLL, 1);
    DEUTUNG(0, 58750, NBR_D_VOLL, 0);
    DEUTUNG(0, 70000, NBR_D_UNBEKANNT, -1);
    DEUTUNG(0, 53000, NBR_D_UNBEKANNT, -1);
    DEUTUNG(9, 61750, NBR_D_VOLL, 1);        // der Siebträger des Rezepts ist gelöscht
    PRUEFE(nbr_deuten(&keine, 0, 60000, 180).art == NBR_D_UNBEKANNT);
    // Gefüllt wiegt C so viel wie A leer. Ohne Angabe im Rezept gilt, was angesagt ist: leer
    nbr_siebe_t z = {0};
    nbr_sieb_setzen(&z, 0, "A", 60000);
    nbr_sieb_setzen(&z, 0, "C", 58200);
    PRUEFE(nbr_deuten(&z, 0, 60000, 180).art == NBR_D_LEER && nbr_deuten(&z, 1, 60000, 180).i == 0);
    PRUEFE(nbr_deuten(&z, 2, 60000, 180).art == NBR_D_VOLL && nbr_deuten(&z, 2, 60000, 180).i == 1, "das Rezept entscheidet");
    // Zwei fast gleich schwere
    memset(&z, 0, sizeof z);
    nbr_sieb_setzen(&z, 0, "A", 60000);
    nbr_sieb_setzen(&z, 0, "B", 60300);
    nbr_deutung_t d = nbr_deuten(&z, 0, 62050, 180);
    PRUEFE(d.art == NBR_D_OFFEN && d.i == 1, "17,5 g liegt näher an 18 als 20,5 g");
    d = nbr_deuten(&z, 1, 62050, 180);
    PRUEFE(d.art == NBR_D_VOLL && d.i == 0, "das Rezept entscheidet");
    d = nbr_deuten(&z, 0, 60100, 180);
    PRUEFE(d.art == NBR_D_LEER && d.i == 0, "der nächste");
    PRUEFE(nbr_passt(1750, 180) && !nbr_passt(1250, 180) && !nbr_passt(2350, 180) && nbr_passt(1260, 180) && nbr_passt(2340, 180));
    PRUEFE(nbr_passt(1800, 0) && !nbr_passt(200, 0) && !nbr_passt(9000, 0), "keine Menge eingestellt");
    // Leergewicht für die Seite „Dosis“
    PRUEFE(nbr_leer(&l, 0, 61750, 180) == 60000 && nbr_leer(&l, 0, 49800, 180) == 48000);
    PRUEFE(nbr_leer(&l, 0, 0, 180) == 57000 && nbr_leer(&l, 3, 0, 180) == 48000, "nichts darauf: der des Rezepts, sonst der erste");
    PRUEFE(nbr_leer(&l, 3, 49000, 180) == 48000 && nbr_leer(&keine, 0, 60000, 180) == 0);
}

// ------------------------------------------------------------------ Ablauf
static nbr_t b;
static nbr_siebe_t siebe;
static nbr_ein_t e;
static int getan;                     // alles seit dem letzten Blick
static int an_n;

static void lauf(int ms)
{
    for (int i = 0; i < ms; i += 200) {
        e.ms += 200;
        const int t = nbr_takt(&b, &e);
        getan |= t;
        an_n += !!(t & NBR_T_AN);
    }
}

static int tat(void)
{
    const int t = getan;
    getan = 0;
    return t;
}

static void lage(uint8_t l) { e.w = (nwz_stand_t){.lage = l}; }

// legt es darauf: erst unruhig, dann ruhig
static void drauf(int32_t cg)
{
    e.w = (nwz_stand_t){.lage = NWZ_S_DA, .wert = true, .brutto_cg = cg + 900};
    lauf(400);
    e.w.brutto_cg = cg, e.w.ruhig = true;
    lauf(400);
}

static void los(void)
{
    siebe = drei();
    e = (nbr_ein_t){.ms = 5000000, .siebe = &siebe, .soll_dg = 180, .bereit = true};
    lage(NWZ_S_RUHT);
    nbr_start(&b, e.ms);
    getan = an_n = 0;
}

static void bis_leer(void)
{
    los();
    lauf(200);
    drauf(0);
    tat();
}

static void ganz(void)
{
    los();
    PRUEFE(b.stand == NBR_WAAGE);
    lauf(200);
    PRUEFE(tat() == NBR_T_AN, "die Rocket schaltet sie ein");
    lage(NWZ_S_VERBINDET);
    lauf(2000);
    lage(NWZ_S_DA);
    lauf(400);
    PRUEFE(b.stand == NBR_WAAGE && !(tat() & ~NBR_T_AN));
    drauf(0);
    PRUEFE(b.stand == NBR_LEER);
    e.w.brutto_cg = 59980, e.w.ruhig = false;
    lauf(400);
    PRUEFE(b.stand == NBR_LEER, "noch unruhig");
    drauf(60120);
    PRUEFE(b.stand == NBR_MAHLEN && b.sieb == 1 && tat() == NBR_T_MUEHLE, "2er erkannt, Mühle an");
    lauf(5000);
    PRUEFE(b.stand == NBR_MAHLEN && !tat(), "er steht noch leer da");
    drauf(0);
    PRUEFE(b.stand == NBR_MAHLEN);
    e.w = (nwz_stand_t){.lage = NWZ_S_DA, .wert = true, .brutto_cg = 61200};
    lauf(400);
    PRUEFE(b.stand == NBR_WIEGEN && b.netto_cg == 1080 && !b.zu && !b.gewogen, "live, noch nichts übernommen: %d", (int)b.netto_cg);
    drauf(61870);
    PRUEFE(b.stand == NBR_HEBEL && b.gewogen && b.dosis_cg == 1750 && tat() == NBR_T_DOSIS, "gegen das frische Leergewicht, nicht das gespeicherte: %d", (int)b.dosis_cg);
    lauf(3000);
    PRUEFE(!tat(), "nur einmal");
    drauf(0);
    lauf(60000);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1750 && !tat(), "tampern");
    e.hebel = true;
    lauf(200);
    PRUEFE(b.stand == NBR_AUS && tat() == NBR_T_AUS);
    lauf(2000);
    PRUEFE(!tat());
}

static void zu_viel(void)
{
    bis_leer();
    drauf(60000);
    drauf(0);
    tat();
    drauf(61100);
    PRUEFE(b.stand == NBR_WIEGEN && b.zu == -1 && !tat(), "zu wenig");
    drauf(0);
    PRUEFE(b.stand == NBR_MAHLEN && !b.zu, "nachmahlen");
    drauf(62500);
    PRUEFE(b.stand == NBR_WIEGEN && b.zu == 1 && !tat());
    e.w.ruhig = false, e.w.brutto_cg = 62000;
    lauf(200);
    PRUEFE(b.zu == 0);
    drauf(61800);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1800 && tat() == NBR_T_DOSIS);
    drauf(61700);
    PRUEFE(b.dosis_cg == 1700 && tat() == NBR_T_DOSIS, "etwas herausgenommen");
    e.w.brutto_cg = 61710;
    lauf(1000);
    PRUEFE(b.dosis_cg == 1700 && !tat(), "Zappeln");
    drauf(63500);
    PRUEFE(b.dosis_cg == 1700 && !tat() && b.stand == NBR_HEBEL, "die Hand oder der Tamper drückt darauf");
}

static void auf_der_waage_gemahlen(void)
{
    bis_leer();
    drauf(60000);
    drauf(60100);
    PRUEFE(b.stand == NBR_MAHLEN, "1 g ist noch kein Kaffee");
    drauf(61800);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1800, "er stand die ganze Zeit darauf");
}

static void gefuellt(void)
{
    bis_leer();
    drauf(61750);
    PRUEFE(b.stand == NBR_HEBEL && b.sieb == 1 && b.dosis_cg == 1750 && b.gewogen && tat() == NBR_T_DOSIS, "gleich gefüllt aufgestellt");
    // Er stand schon darauf, bevor die Waage da war, und sie lief schon
    los();
    lauf(200);
    drauf(49800);
    lauf(400);
    PRUEFE(b.stand == NBR_HEBEL && b.sieb == 2 && b.dosis_cg == 1800);
    // Mehrere passen: Die Waage fragt nach dem leeren. Kommt er unverändert zurück, war er gefüllt
    bis_leer();
    nbr_sieb_setzen(&siebe, 0, "Fast gleich", 60300);
    drauf(62050);
    PRUEFE(b.stand == NBR_MAHLEN && !(tat() & NBR_T_DOSIS));
    drauf(0);
    drauf(62040);
    PRUEFE(b.stand == NBR_HEBEL && b.sieb == 3 && b.dosis_cg == 1740, "%d %d %d", b.stand, b.sieb, (int)b.dosis_cg);
    // … und anders zurück, war er leer
    bis_leer();
    nbr_sieb_setzen(&siebe, 0, "Fast gleich", 60300);
    drauf(62050);
    drauf(0);
    drauf(63850);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1800 && b.sieb == -1);
}

static void unbekannt(void)
{
    bis_leer();
    drauf(70000);
    PRUEFE(b.stand == NBR_MAHLEN && b.sieb == -1, "nicht angelegt geht auch");
    drauf(0);
    drauf(71800);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1800);
    bis_leer();
    drauf(2000);
    PRUEFE(b.stand == NBR_LEER, "ein Löffel ist kein Siebträger");
    drauf(250000);
    PRUEFE(b.stand == NBR_LEER);
}

static void genullt_mit_siebtraeger(void)
{
    // Beim Einschalten stand er schon darauf: Sie zeigt 0, und ohne ihn −600 g
    bis_leer();
    drauf(-60000);
    PRUEFE(b.stand == NBR_LEER);
    drauf(0);
    PRUEFE(b.stand == NBR_MAHLEN && b.sieb == 1, "%d", b.stand);
    drauf(-60000);
    drauf(1800);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1800, "%d", (int)b.dosis_cg);
}

static void waage_weg(void)
{
    los();
    lage(NWZ_S_VERBINDET);
    lauf(NBR_FEHLT_MS - 400);
    PRUEFE(b.stand == NBR_WAAGE);
    lauf(800);
    PRUEFE(b.stand == NBR_FEHLT);
    tat();
    lauf(5000);
    PRUEFE(!tat() || tat() == 0, "nichts übernommen");
    drauf(0);
    PRUEFE(b.stand == NBR_LEER, "doch noch da");
    los();
    lage(NWZ_S_WEG);
    lauf(NBR_FEHLT_MS + 400);
    nbr_weiter(&b, e.ms);
    PRUEFE(b.stand == NBR_HEBEL && !b.gewogen);
    tat();
    lauf(NBR_FEHLT_MS + 5000);
    PRUEFE(b.stand == NBR_HEBEL && !(tat() & NBR_T_DOSIS), "die Menge des Rezepts bleibt");
    los();
    nbr_weiter(&b, e.ms);
    PRUEFE(b.stand == NBR_WAAGE, "nur wenn sie fehlt");
    // Keine eingerichtet
    los();
    lage(NWZ_S_KEINE);
    lauf(400);
    PRUEFE(b.stand == NBR_FEHLT);
    // Beim Mahlen schaltet sie sich selbst ab: wieder an, das Leergewicht bleibt
    bis_leer();
    drauf(60000);
    drauf(0);
    tat(), an_n = 0;
    lage(NWZ_S_AUS);
    lauf(4000);
    PRUEFE(b.stand == NBR_MAHLEN && tat() == NBR_T_AN && an_n >= 1 && an_n <= 3, "%d", an_n);
    drauf(0);
    drauf(61800);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1800);
    // … und mit dem Siebträger darauf genullt
    bis_leer();
    drauf(60000);
    drauf(0);
    lage(NWZ_S_AUS);
    lauf(1000);
    drauf(0);
    drauf(-61800);
    drauf(0);
    PRUEFE(b.stand == NBR_HEBEL && b.dosis_cg == 1800, "%d %d", b.stand, (int)b.dosis_cg);
}

static void ende(void)
{
    bis_leer();
    lauf(NBR_ENDE_MS - 2000);
    PRUEFE(b.stand == NBR_LEER);
    lauf(4000);
    PRUEFE(b.stand == NBR_AUS && (tat() & NBR_T_AUS), "vergessen");
    bis_leer();
    lauf(NBR_ENDE_MS - 2000);
    drauf(60000);
    lauf(NBR_ENDE_MS - 2000);
    PRUEFE(b.stand == NBR_MAHLEN, "jeder Schritt zählt neu");
    PRUEFE(nbr_ende(&b) == NBR_T_AUS && b.stand == NBR_AUS && nbr_ende(&b) == 0);
    bis_leer();
    e.bereit = false;
    lauf(200);
    PRUEFE(b.stand == NBR_AUS && tat() == NBR_T_AUS, "Standby");
    PRUEFE(nbr_takt(&b, &e) == 0);
}

int main(void)
{
    liste();
    namen();
    merken();
    deuten();
    ganz();
    zu_viel();
    auf_der_waage_gemahlen();
    gefuellt();
    unbekannt();
    genullt_mit_siebtraeger();
    waage_weg();
    ende();
    printf("brauen_test: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler != 0;
}
