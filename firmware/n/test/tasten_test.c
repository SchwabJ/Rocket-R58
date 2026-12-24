// Host-Test der Tastenfolgen im Betrieb „Eigenes DWIN“ (n_tasten.c über n_emul.c) gegen eine nachgebaute Maschine.
//
// Die Maschine steht in maschine_nachbau.h.
// Fehler zum Einschalten: keine Quittung, falsche Seite, Wert bleibt, Maschine still.
//
// Teil A: Tastenfolgen direkt (nt_start/nt_schritt), dazu Schalter mit Zielwert (schon am Ziel: keine Taste; Taste
// auf der Seite des Displays nur, wenn sie zum Ziel führt) und Abbruch von außen (nt_abbrechen).
// Teil B: Kern mit Sendeweg über Emulation und Maschine: Absichten aus Web, lokal (eigenes DWIN) und Matter bis zur
// Bestätigung, Ablehnungen (°F, Dampfkessel aus), Abbruch mit Grund, Absicht ersetzt bzw. Sperre mitten in der
// Folge (danach keine Taste mehr), ohne Sendeweg (keine Sendefreigabe) wie bisher.
// Aufruf: tasten_test <protokoll.json>   Rückgabe 0 = alles gut.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "maschine_nachbau.h"
#include "n_dgus.h"
#include "n_emul.h"
#include "n_intern.h"
#include "n_tasten.h"

static int g_fehler, g_faelle;

#define PRUEFE(b, ...)                                      \
    do {                                                    \
        g_faelle++;                                         \
        if (!(b)) {                                         \
            g_fehler++;                                     \
            printf("  FEHLER %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                            \
            printf("\n");                                   \
        }                                                   \
    } while (0)

static void maschine_neu(maschine_t *m, ne_t *e, n_kern_t *k, int64_t ms)
{
    memset(m, 0, sizeof *m);
    m->e = e;
    m->k = k;
    m->soll_k = 96;
    m->soll_d = 124;
    m->dampf_an = 1;
    handshake(m, ms);
}

// ------------------------------------------------------------------ Teil A: Tastenfolgen direkt
typedef struct {
    maschine_t m;
    ne_t *e;
    nt_t t;
    int64_t ms;
    bool fertig, ok;
    int ziel;               // Zielwert für Schalter-Tasten (0/1), -1 = keiner
    char grund[NT_GRUND_MAX];
} stand_t;

static void stand_neu(stand_t *s)
{
    memset(s, 0, sizeof *s);
    s->e = ne_neu();
    nt_init(&s->t);
    s->ziel = -1;
    s->ms = 1000;
    maschine_neu(&s->m, s->e, NULL, s->ms);
    s->ms += 1000;
}

static void laufen(stand_t *s, int64_t dauer_ms)
{
    const int64_t bis = s->ms + dauer_ms;
    for (; s->ms < bis; s->ms += 10) {
        maschine_takt(&s->m, s->ms);
        ne_schritt(s->e, s->ms);
        nt_schritt(&s->t, s->e, s->ms);
        uint16_t id;
        bool ok;
        char g[NT_GRUND_MAX];
        if (nt_ergebnis(&s->t, &id, &ok, g, sizeof g)) {
            s->fertig = true;
            s->ok = ok;
            snprintf(s->grund, sizeof s->grund, "%s", g);
        }
    }
}

static n_weg_t weg(int n, ...)
{
    n_weg_t w;
    memset(&w, 0, sizeof w);
    va_list ap;
    va_start(ap, n);
    for (int i = 0; i < n; i++) {
        w.s[i].taste = (uint16_t)va_arg(ap, int);
        w.s[i].seite = (uint16_t)va_arg(ap, int);
    }
    va_end(ap);
    w.n = (uint8_t)n;
    return w;
}

static bool folge(stand_t *s, n_weg_t w, char *grund, size_t max)
{
    static uint16_t id = 1;
    n_sendeauftrag_t a;
    memset(&a, 0, sizeof a);
    a.id = id++;
    a.quelle = "web";
    a.weg = w;
    a.hat_wert = s->ziel >= 0;
    a.wert = s->ziel;
    s->fertig = false;
    s->grund[0] = 0;
    return nt_start(&s->t, s->e, &a, s->ms + 45000, s->ms, grund, max);
}

// Folge starten und bis zum Ende laufen lassen
static bool durch(stand_t *s, n_weg_t w)
{
    char g[NT_GRUND_MAX];
    if (!folge(s, w, g, sizeof g)) {
        snprintf(s->grund, sizeof s->grund, "abgelehnt: %s", g);
        return false;
    }
    for (int i = 0; i < 500 && !s->fertig; i++) laufen(s, 100);
    return s->fertig && s->ok;
}

static void sauber(stand_t *s, const char *fall)
{
    PRUEFE(s->e->anzahl == 0 && ne_wort(s->e, NE_VP_TASTE) == 0, "%s: nach dem Ende wartet noch eine Taste", fall);
}

static void teil_a(void)
{
    printf("Teil A: Tastenfolgen gegen die nachgebaute Maschine\n");
    stand_t s;
    char g[NT_GRUND_MAX];

    // Kaffee-Soll 96 → 98 von der Hauptseite: 2 → 23 → 4 meldet das Display selbst, dann 1, 3, 3, 47
    stand_neu(&s);
    PRUEFE(durch(&s, weg(6, 0, 23, 0, 4, 1, 4, 3, 5, 3, 5, 47, 5)), "Kaffee-Soll +2: %s", s.grund);
    PRUEFE(s.m.soll_k == 98 && s.m.seite == 4, "Kaffee-Soll +2: Soll %u, Seite %u", s.m.soll_k, s.m.seite);
    PRUEFE(s.m.n_tasten == 4 && s.m.tasten[0][0] == 1 && s.m.tasten[0][1] == 4 && s.m.tasten[1][0] == 3 &&
               s.m.tasten[1][1] == 5 && s.m.tasten[3][0] == 47,
           "Kaffee-Soll +2: Tasten an der Maschine falsch (%d)", s.m.n_tasten);
    PRUEFE(s.t.z.seitenmeldungen == 2 && s.t.z.tasten == 4 && s.t.z.folgen_ok == 1, "Kaffee-Soll +2: Zähler");
    sauber(&s, "Kaffee-Soll +2");
    // −1 vom Menü aus (die Maschine steht nach Taste 47 auf Seite 4)
    PRUEFE(durch(&s, weg(3, 1, 4, 4, 5, 47, 5)), "Kaffee-Soll −1: %s", s.grund);
    PRUEFE(s.m.soll_k == 97, "Kaffee-Soll −1: Soll %u", s.m.soll_k);
    // Rückfall auf die Hauptseite nach 60 s ohne Taste (macht die Maschine selbst)
    laufen(&s, 61000);
    PRUEFE(ne_wort(s.e, NE_VP_SEITE) == 2, "Rückfall: Seite %u", ne_wort(s.e, NE_VP_SEITE));
    // Standby und Ein
    PRUEFE(durch(&s, weg(2, 0, 23, 10, 23)), "Standby: %s", s.grund);
    PRUEFE(s.m.seite == 1 && ne_wort(s.e, 0x0082) == 0x0A00, "Standby: Seite %u, Helligkeit %04X", s.m.seite,
           ne_wort(s.e, 0x0082));
    PRUEFE(durch(&s, weg(1, 11, 1)), "Ein: %s", s.grund);
    PRUEFE(s.m.seite == 2 && ne_wort(s.e, 0x0082) == 0x3F00, "Ein: Seite %u", s.m.seite);
    // ECO an (Seite bleibt 4, VP 1101 kippt)
    s.ziel = 1;
    PRUEFE(durch(&s, weg(3, 0, 23, 0, 4, 9, 4)), "ECO: %s", s.grund);
    PRUEFE(s.m.eco == 1 && ne_wort(s.e, 0x1101) == 1, "ECO: %u", s.m.eco);
    // ECO an, obwohl schon an: keine Taste, auch keine Seitenmeldung
    {
        const int n0 = s.m.n_tasten;
        const uint32_t m0 = s.t.z.seitenmeldungen;
        PRUEFE(durch(&s, weg(1, 9, 4)), "ECO schon an: %s", s.grund);
        PRUEFE(s.m.n_tasten == n0 && s.t.z.seitenmeldungen == m0 && s.m.eco == 1 && s.t.z.kipp_am_ziel == 1,
               "ECO schon an: %d Tasten, ECO %u", s.m.n_tasten - n0, s.m.eco);
    }
    // Dampfkessel aus, nach dem Rückfall wieder an: Taste 1 landet dann auf Seite 6, dort schaltet Taste 8 ein
    s.ziel = 0;
    PRUEFE(durch(&s, weg(2, 1, 4, 8, 5)), "Dampfkessel aus: %s", s.grund);
    PRUEFE(s.m.dampf_an == 0 && s.m.seite == 6, "Dampfkessel aus: %u, Seite %u", s.m.dampf_an, s.m.seite);
    laufen(&s, 61000);
    // „Dampfkessel aus“, obwohl schon aus: Taste 8 auf Seite 6 würde ihn EINschalten. Keine Taste.
    {
        const int n0 = s.m.n_tasten;
        PRUEFE(durch(&s, weg(4, 0, 23, 0, 4, 1, 4, 8, 5)), "Dampfkessel schon aus: %s", s.grund);
        PRUEFE(s.m.n_tasten == n0 && s.m.dampf_an == 0, "Dampfkessel schon aus: %d Tasten, Dampf %u",
               s.m.n_tasten - n0, s.m.dampf_an);
    }
    s.ziel = 1;
    PRUEFE(durch(&s, weg(4, 0, 23, 0, 4, 1, 4, 8, 5)), "Dampfkessel an: %s", s.grund);
    PRUEFE(s.m.dampf_an == 1 && s.m.seite == 5, "Dampfkessel an: %u, Seite %u", s.m.dampf_an, s.m.seite);
    s.ziel = -1;
    // Dampf-Soll 124 → 126
    PRUEFE(durch(&s, weg(4, 47, 5, 1, 4, 2, 5, 5, 7)), "Dampf-Soll +1: %s", s.grund);
    PRUEFE(durch(&s, weg(2, 5, 7, 47, 7)), "Dampf-Soll +1 und zurück: %s", s.grund);
    PRUEFE(s.m.soll_d == 126 && s.m.seite == 4, "Dampf-Soll: %u, Seite %u", s.m.soll_d, s.m.seite);
    ne_frei(s.e);

    // Fehler: keine Quittung
    stand_neu(&s);
    s.m.keine_quittung = true;
    PRUEFE(!durch(&s, weg(2, 0, 23, 10, 23)) && strstr(s.grund, "keine Quittung"), "keine Quittung: „%s“", s.grund);
    PRUEFE(s.t.z.folgen_abgebrochen == 1 && strstr(s.t.letzter_grund, "Quittung"), "keine Quittung: Zähler");
    sauber(&s, "keine Quittung");
    ne_frei(s.e);

    // Fehler: falsche Seite nach Taste 1 (Maschine öffnet Seite 7 statt 5)
    stand_neu(&s);
    s.m.falsche_seite = 7;
    PRUEFE(!durch(&s, weg(5, 0, 23, 0, 4, 1, 4, 3, 5, 47, 5)) && strstr(s.grund, "auf Seite 7 statt auf Seite 5"),
           "falsche Seite: „%s“", s.grund);
    PRUEFE(s.m.n_tasten == 1, "falsche Seite: nach dem Abbruch noch Tasten gedrückt (%d)", s.m.n_tasten);
    ne_frei(s.e);

    // Fehler: Wert ändert sich nicht
    stand_neu(&s);
    s.m.wert_bleibt = true;
    PRUEFE(!durch(&s, weg(5, 0, 23, 0, 4, 1, 4, 3, 5, 47, 5)) && strstr(s.grund, "Wert ändert sich nicht"),
           "Wert bleibt: „%s“", s.grund);
    PRUEFE(s.m.n_tasten == 2, "Wert bleibt: nach dem Abbruch noch Tasten gedrückt (%d)", s.m.n_tasten);
    ne_frei(s.e);

    // Fehler: Display steht nicht auf der Seite der Taste (Standby vom Menü aus, kein belegter Weg zu Seite 23)
    stand_neu(&s);
    PRUEFE(durch(&s, weg(2, 0, 23, 0, 4)), "Seitenmeldungen: %s", s.grund);
    PRUEFE(!durch(&s, weg(1, 10, 23)) && strstr(s.grund, "Seite stimmt nicht"), "Seite stimmt nicht: „%s“", s.grund);
    PRUEFE(s.m.n_tasten == 0, "Seite stimmt nicht: Taste gedrückt");
    PRUEFE(!durch(&s, weg(1, 0, 23)) && strstr(s.grund, "nicht belegt"), "Seitenwechsel 4 → 23: „%s“", s.grund);
    // nicht belegte Tasten: gar nicht erst anfangen
    PRUEFE(!folge(&s, weg(1, 3, 6), g, sizeof g) && strstr(g, "noch nicht belegt"), "Taste 3 auf 6: „%s“", g);
    PRUEFE(!folge(&s, weg(1, 7, 5), g, sizeof g) && strstr(g, "noch nicht belegt"), "Taste 7 (°C/°F): „%s“", g);
    PRUEFE(!folge(&s, weg(1, 0, 7), g, sizeof g) && strstr(g, "noch nicht belegt"), "Seitenwechsel nach 7: „%s“", g);
    PRUEFE(!folge(&s, weg(0), g, sizeof g), "leere Folge angenommen");
    // höchstens eine Folge zugleich
    laufen(&s, 61000);
    s.ziel = 1;
    PRUEFE(folge(&s, weg(3, 0, 23, 0, 4, 9, 4), g, sizeof g), "ECO: %s", g);
    s.ziel = -1;
    PRUEFE(!folge(&s, weg(2, 0, 23, 10, 23), g, sizeof g) && strstr(g, "läuft schon"), "zweite Folge: „%s“", g);
    for (int i = 0; i < 100 && !s.fertig; i++) laufen(&s, 100);
    PRUEFE(s.fertig && s.ok, "ECO nach Ablehnung der zweiten Folge: %s", s.grund);
    // Frist der Absicht
    {
        n_sendeauftrag_t a;
        memset(&a, 0, sizeof a);
        a.id = 900;
        a.weg = weg(2, 1, 4, 47, 5);   // das Display steht nach ECO noch im Menü
        s.fertig = false;
        PRUEFE(nt_start(&s.t, s.e, &a, s.ms + 700, s.ms, g, sizeof g), "Frist: %s", g);
        laufen(&s, 3000);
        PRUEFE(s.fertig && !s.ok && strstr(s.grund, "Frist"), "Frist: „%s“", s.grund);
        sauber(&s, "Frist");
    }
    ne_frei(s.e);

    // Schalter ohne Zielwert: abgelehnt
    stand_neu(&s);
    PRUEFE(!folge(&s, weg(3, 0, 23, 0, 4, 9, 4), g, sizeof g) && strstr(g, "ohne Zielwert"), "ECO ohne Ziel: „%s“",
           g);
    // Wert erreicht das Ziel während der Navigation (Dampfkessel am Gerät ausgeschaltet): Taste 8 entfällt
    s.ziel = 0;
    PRUEFE(folge(&s, weg(4, 0, 23, 0, 4, 1, 4, 8, 5), g, sizeof g), "Dampf aus unterwegs: %s", g);
    {
        const uint16_t aus = 0;
        s.m.dampf_an = 0;
        schreiben(&s.m, 0x1105, &aus, 1, s.ms);
    }
    for (int i = 0; i < 100 && !s.fertig; i++) laufen(&s, 100);
    PRUEFE(s.fertig && s.ok && s.m.n_tasten == 1 && s.m.dampf_an == 0 && s.t.z.kipp_am_ziel == 1,
           "Dampf aus unterwegs: %s, %d Tasten, Dampf %u", s.grund, s.m.n_tasten, s.m.dampf_an);
    ne_frei(s.e);
    // Taste auf der Seite des Displays führt nicht zum Ziel (Seite 5 = an, VP 1105 aber 0): Abbruch ohne Taste 8
    stand_neu(&s);
    s.ziel = 1;
    {
        const uint16_t aus = 0;
        schreiben(&s.m, 0x1105, &aus, 1, s.ms);   // N liest 0, die Maschine öffnet mit Taste 1 trotzdem Seite 5
    }
    PRUEFE(!durch(&s, weg(4, 0, 23, 0, 4, 1, 4, 8, 5)) && strstr(s.grund, "passt nicht"), "Dampf an, Seite 5: „%s“",
           s.grund);
    PRUEFE(s.m.n_tasten == 1 && s.m.dampf_an == 1, "Dampf an, Seite 5: %d Tasten", s.m.n_tasten);
    sauber(&s, "Dampf an, Seite 5");
    ne_frei(s.e);
    // Abbruch durch den Kern mitten in der Folge: eingereihte Taste verworfen, danach keine Taste mehr
    stand_neu(&s);
    PRUEFE(folge(&s, weg(6, 0, 23, 0, 4, 1, 4, 3, 5, 3, 5, 47, 5), g, sizeof g), "Abbruch: %s", g);
    for (int i = 0; i < 300 && s.m.n_tasten < 2; i++) laufen(&s, 10);
    for (int i = 0; i < 300 && s.e->anzahl == 0; i++) laufen(&s, 10);   // nächste Taste eingereiht, noch nicht gelesen
    {
        const int n0 = s.m.n_tasten;
        PRUEFE(s.e->anzahl > 0, "Abbruch: keine Taste eingereiht");
        PRUEFE(nt_abbrechen(&s.t, s.e, s.t.id, s.ms, "ersetzt"), "Abbruch: nicht abgebrochen");
        PRUEFE(!nt_abbrechen(&s.t, s.e, s.t.id, s.ms, "ersetzt"), "Abbruch: zweimal abgebrochen");
        laufen(&s, 5000);
        PRUEFE(s.m.n_tasten == n0 && !s.fertig && !s.t.laeuft, "Abbruch: danach %d Tasten, Ergebnis %d",
               s.m.n_tasten - n0, s.fertig);
        sauber(&s, "Abbruch");
    }
    ne_frei(s.e);

    // Maschine still (Hauptplatine steht): Seitenmeldung nicht gelesen, Taste nicht quittiert
    stand_neu(&s);
    s.m.still = true;
    PRUEFE(!durch(&s, weg(2, 0, 23, 10, 23)) && strstr(s.grund, "fragt das Display nicht ab"), "still: „%s“", s.grund);
    PRUEFE(!durch(&s, weg(1, 10, 23)) && strstr(s.grund, "keine Quittung"), "still, Taste: „%s“", s.grund);
    ne_frei(s.e);

    // Nach einem Neustart von N ohne Handshake: Seite unbekannt
    {
        ne_t *e = ne_neu();
        nt_t t;
        nt_init(&t);
        n_sendeauftrag_t a;
        memset(&a, 0, sizeof a);
        a.weg = weg(1, 11, 1);
        PRUEFE(!nt_start(&t, e, &a, 99999, 0, g, sizeof g) && strstr(g, "Seite des Displays unbekannt"),
               "ohne Handshake: „%s“", g);
        ne_frei(e);
    }
}

// ------------------------------------------------------------------ Teil B: Kern, Sendeweg, Emulation, Maschine
typedef struct {
    maschine_t m;
    ne_t *e;
    nt_t t;
    n_kern_t *k;
    int64_t ms;
    char grund[NT_GRUND_MAX];
    int auftraege, abbrueche;
} kern_stand_t;

static bool weg_ausfuehren(void *ctx, const n_sendeauftrag_t *a)
{
    kern_stand_t *s = ctx;
    s->auftraege++;
    return nt_start(&s->t, s->e, a, a->frist_ms, s->ms, s->grund, sizeof s->grund);
}

static const char *weg_grund(void *ctx) { return ((kern_stand_t *)ctx)->grund; }

static void weg_abbrechen(void *ctx, uint16_t id)
{
    kern_stand_t *s = ctx;
    if (nt_abbrechen(&s->t, s->e, id, s->ms, "Absicht im Kern beendet")) s->abbrueche++;
}

static char *datei(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *p = calloc((size_t)n + 1, 1);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) {
        free(p);
        p = NULL;
    }
    fclose(f);
    return p;
}

static void k_laufen(kern_stand_t *s, int64_t dauer_ms)
{
    const int64_t bis = s->ms + dauer_ms;
    for (; s->ms < bis; s->ms += 10) {
        maschine_takt(&s->m, s->ms);
        ne_schritt(s->e, s->ms);
        nt_schritt(&s->t, s->e, s->ms);
        uint16_t id;
        bool ok;
        char g[NT_GRUND_MAX];
        if (nt_ergebnis(&s->t, &id, &ok, g, sizeof g) && !ok) n_kern_absicht_scheitern(s->k, id, g);
        if (s->ms % 200 == 0) n_kern_schritt(s->k, s->ms);
    }
}

static bool k_neu(kern_stand_t *s, const char *vertrag, bool mit_sendeweg)
{
    memset(s, 0, sizeof *s);
    n_plattform_t pf;
    memset(&pf, 0, sizeof pf);
    if (mit_sendeweg) {
        pf.sendeweg.ctx = s;
        pf.sendeweg.ausfuehren = weg_ausfuehren;
        pf.sendeweg.grund = weg_grund;
        pf.sendeweg.abbrechen = weg_abbrechen;
    }
    s->ms = 1796805720000LL;
    char fehler[200] = "";
    s->k = n_kern_neu(vertrag, strlen(vertrag), "1a", &pf, s->ms, fehler, sizeof fehler);
    if (!s->k) {
        printf("  Kern startet nicht: %s\n", fehler);
        return false;
    }
    s->e = ne_neu();
    nt_init(&s->t);
    maschine_neu(&s->m, s->e, s->k, s->ms);
    k_laufen(s, 3000);
    return true;
}

static void k_frei(kern_stand_t *s)
{
    n_kern_frei(s->k);
    ne_frei(s->e);
}

// POST /api/v1/absicht. Rückgabe HTTP-Status, id und Grund
static int absicht(kern_stand_t *s, const char *quelle, const char *koerper, int *id, char *grund, size_t max)
{
    n_json_t aus;
    nj_init(&aus, 512);
    const int st = n_kern_api(s->k, "POST", "/api/v1/absicht", NULL, koerper, strlen(koerper), quelle, &aus);
    cJSON *j = cJSON_Parse(aus.p);
    *id = 0;
    if (grund && max) grund[0] = 0;
    if (j) {
        const cJSON *i = cJSON_GetObjectItemCaseSensitive(j, "id");
        if (cJSON_IsNumber(i)) *id = i->valueint;
        const cJSON *f = cJSON_GetObjectItemCaseSensitive(j, "fehler");
        if (cJSON_IsString(f) && grund) snprintf(grund, max, "%s", f->valuestring);
        cJSON_Delete(j);
    }
    nj_frei(&aus);
    return st;
}

// Bis die Absicht nicht mehr aussteht (höchstens 60 s)
static const na_eintrag_t *abwarten(kern_stand_t *s, int id)
{
    const na_eintrag_t *e = NULL;
    for (int i = 0; i < 600; i++) {
        e = na_finden(s->k, id);
        if (!e || e->zustand != NA_AUSSTEHEND) break;
        k_laufen(s, 100);
    }
    // Die Folge kann nach der Bestätigung noch weiterlaufen (Taste 47 zurück ins Menü): bis zum Ende warten
    for (int i = 0; i < 100 && s->t.laeuft; i++) k_laufen(s, 100);
    return e;
}

static const char *zustand(const na_eintrag_t *e)
{
    return !e ? "fehlt" : e->zustand == NA_ERLEDIGT ? "erledigt" : e->zustand == NA_GESCHEITERT ? "gescheitert" : "ausstehend";
}

static void teil_b(const char *vertrag)
{
    printf("Teil B: Kern mit Sendeweg über die Emulation\n");
    kern_stand_t s;
    char g[240];
    int id;
    if (!k_neu(&s, vertrag, true)) {
        g_fehler++;
        return;
    }
    const n_wert_t *soll = &s.k->wert[RP_W_KESSEL_KAFFEE_SOLL], *seite = &s.k->wert[RP_W_MASCHINE_SEITE];
    PRUEFE(soll->art == NW_ZAHL && soll->z == 96 && seite->art == NW_ZAHL && seite->z == 2,
           "Kern sieht Soll und Seite nicht (Soll %g, Seite %g)", soll->z, seite->z);

    // Web: Kaffee-Soll 98, bestätigt durch VP 1103 auf der Leitung
    PRUEFE(absicht(&s, "web", "{\"art\":\"soll_kaffee\",\"wert\":98}", &id, g, sizeof g) == 202, "Soll 98: %s", g);
    const na_eintrag_t *e = abwarten(&s, id);
    PRUEFE(e && e->zustand == NA_ERLEDIGT && s.m.soll_k == 98, "Soll 98: %s (%s), Maschine %u", zustand(e),
           e ? e->grund : "", s.m.soll_k);
    PRUEFE(s.m.n_tasten == 4, "Soll 98: %d Tasten an der Maschine", s.m.n_tasten);

    // Matter: Standby direkt danach. Die Maschine steht noch im Menü, N geht wie das Display über Seite 2 nach 23
    PRUEFE(n_kern_matter_befehl(s.k, 4, false, g, sizeof g) == 202, "Matter Standby: %s", g);
    e = abwarten(&s, s.k->naechste_id - 1);
    PRUEFE(e && e->zustand == NA_ERLEDIGT && s.m.seite == 1, "Matter Standby: %s „%s“, Seite %u", zustand(e),
           e ? e->grund : "", s.m.seite);
    PRUEFE(e && strcmp(e->quelle, "matter") == 0, "Matter Standby: Quelle");
    // Matter: Ein aus dem Standby
    PRUEFE(n_kern_matter_befehl(s.k, 4, true, g, sizeof g) == 202, "Matter Ein: %s", g);
    e = abwarten(&s, s.k->naechste_id - 1);
    PRUEFE(e && e->zustand == NA_ERLEDIGT && s.m.seite == 2, "Matter Ein: %s „%s“, Seite %u", zustand(e),
           e ? e->grund : "", s.m.seite);

    // Lokal (eigenes DWIN, n_dwin.c ruft nk_absicht mit Quelle lokal): Dampfkessel aus
    PRUEFE(absicht(&s, "lokal", "{\"art\":\"dampfkessel\",\"wert\":false}", &id, g, sizeof g) == 202, "Dampf aus: %s", g);
    e = abwarten(&s, id);
    PRUEFE(e && e->zustand == NA_ERLEDIGT && s.m.dampf_an == 0, "Dampf aus: %s „%s“", zustand(e), e ? e->grund : "");
    // Bei ausgeschaltetem Dampfkessel ist der Weg zum Soll nicht belegt: vorher ablehnen
    PRUEFE(absicht(&s, "web", "{\"art\":\"soll_kaffee\",\"wert\":96}", &id, g, sizeof g) == 409 &&
               strstr(g, "ausgeschaltetem Dampfkessel"),
           "Soll bei Dampf aus: „%s“", g);
    k_laufen(&s, 61000);
    PRUEFE(absicht(&s, "lokal", "{\"art\":\"dampfkessel\",\"wert\":true}", &id, g, sizeof g) == 202, "Dampf an: %s", g);
    e = abwarten(&s, id);
    PRUEFE(e && e->zustand == NA_ERLEDIGT && s.m.dampf_an == 1, "Dampf an: %s „%s“", zustand(e), e ? e->grund : "");

    // Dampf-Soll
    k_laufen(&s, 61000);
    PRUEFE(absicht(&s, "web", "{\"art\":\"soll_dampf\",\"wert\":122}", &id, g, sizeof g) == 202, "Dampf-Soll: %s", g);
    e = abwarten(&s, id);
    PRUEFE(e && e->zustand == NA_ERLEDIGT && s.m.soll_d == 122, "Dampf-Soll: %s „%s“, %u", zustand(e),
           e ? e->grund : "", s.m.soll_d);

    // Keine zwei Folgen zugleich: die zweite scheitert sofort mit Grund
    k_laufen(&s, 61000);
    PRUEFE(absicht(&s, "web", "{\"art\":\"eco\",\"wert\":true}", &id, g, sizeof g) == 202, "ECO: %s", g);
    int id2;
    PRUEFE(absicht(&s, "web", "{\"art\":\"standby\"}", &id2, g, sizeof g) == 202, "zweite: %s", g);
    e = na_finden(s.k, id2);
    PRUEFE(e && e->zustand == NA_GESCHEITERT && strstr(e->grund, "läuft schon"), "zweite Folge: %s „%s“", zustand(e),
           e ? e->grund : "");
    e = abwarten(&s, id);
    PRUEFE(e && e->zustand == NA_ERLEDIGT && s.m.eco == 1, "ECO: %s „%s“", zustand(e), e ? e->grund : "");

    // Absicht ersetzt mitten in der Soll-Folge: die alte Folge bricht ab, keine weitere Taste von ihr. Die neue
    // Absicht startet vom Heizkessel aus, dorthin gibt es keinen belegten Weg: auch von ihr keine Taste.
    k_laufen(&s, 61000);
    PRUEFE(absicht(&s, "web", "{\"art\":\"soll_kaffee\",\"wert\":93}", &id, g, sizeof g) == 202, "Soll 93: %s", g);
    {
        const int n0 = s.m.n_tasten;
        for (int i = 0; i < 500 && s.m.n_tasten < n0 + 2; i++) k_laufen(&s, 10);   // Taste 1 und erste Taste für weniger
        PRUEFE(s.t.laeuft, "Soll 93: Folge läuft nicht mehr");
        PRUEFE(absicht(&s, "web", "{\"art\":\"soll_kaffee\",\"wert\":96}", &id2, g, sizeof g) == 202, "ersetzt: %s", g);
        e = na_finden(s.k, id);
        PRUEFE(e && e->zustand == NA_GESCHEITERT && strcmp(e->grund, "ersetzt") == 0 && s.abbrueche == 1,
               "ersetzt: %s „%s“, %d Abbrüche", zustand(e), e ? e->grund : "", s.abbrueche);
        const int n1 = s.m.n_tasten;
        PRUEFE(s.e->anzahl == 0 && ne_wort(s.e, NE_VP_TASTE) == 0, "ersetzt: Taste wartet noch");
        k_laufen(&s, 10000);
        PRUEFE(s.m.n_tasten == n1, "ersetzt: danach noch %d Tasten an der Maschine", s.m.n_tasten - n1);
    }
    // Sperre mitten in der Soll-Folge: Absicht gescheitert „gesperrt“, keine weitere Taste
    k_laufen(&s, 61000);
    {
        const int sk = s.m.soll_k;
        char k[64];
        snprintf(k, sizeof k, "{\"art\":\"soll_kaffee\",\"wert\":%d}", sk > 95 ? sk - 3 : sk + 3);
        PRUEFE(absicht(&s, "web", k, &id, g, sizeof g) == 202, "Soll vor Sperre: %s", g);
        const int n0 = s.m.n_tasten;
        for (int i = 0; i < 500 && s.m.n_tasten < n0 + 2; i++) k_laufen(&s, 10);
        PRUEFE(s.t.laeuft, "Sperre: Folge läuft nicht mehr");
        PRUEFE(absicht(&s, "web", "{\"art\":\"sperre\",\"wert\":true}", &id2, g, sizeof g) == 202, "Sperre: %s", g);
        e = na_finden(s.k, id);
        PRUEFE(e && e->zustand == NA_GESCHEITERT && strcmp(e->grund, "gesperrt") == 0 && s.abbrueche == 2 &&
                   !s.t.laeuft,
               "Sperre: %s „%s“, %d Abbrüche", zustand(e), e ? e->grund : "", s.abbrueche);
        const int n1 = s.m.n_tasten;
        k_laufen(&s, 10000);
        PRUEFE(s.m.n_tasten == n1, "Sperre: danach noch %d Tasten an der Maschine", s.m.n_tasten - n1);
        PRUEFE(absicht(&s, "web", "{\"art\":\"sperre\",\"wert\":false}", &id2, g, sizeof g) == 202, "entsperrt: %s", g);
    }
    // Erledigt beendet die Folge nicht (Rückweg 47 läuft zu Ende): kein Abbruch gezählt
    PRUEFE(s.abbrueche == 2, "Abbrüche: %d", s.abbrueche);

    // °F: Sollwerte über Tasten nicht belegt
    s.m.einheit = 1;
    k_laufen(&s, 1000);
    PRUEFE(absicht(&s, "web", "{\"art\":\"soll_kaffee\",\"wert\":95}", &id, g, sizeof g) == 409 && strstr(g, "°F"),
           "°F: „%s“", g);
    s.m.einheit = 0;
    k_laufen(&s, 1000);

    // Maschine quittiert nicht: Absicht scheitert mit Grund, lange vor der Frist
    k_laufen(&s, 61000);
    s.m.keine_quittung = true;
    PRUEFE(absicht(&s, "web", "{\"art\":\"standby\"}", &id, g, sizeof g) == 202, "Standby ohne Quittung: %s", g);
    const int64_t t0 = s.ms;
    e = abwarten(&s, id);
    PRUEFE(e && e->zustand == NA_GESCHEITERT && strstr(e->grund, "keine Quittung") && s.ms - t0 < 9000,
           "ohne Quittung: %s „%s“ nach %lld ms", zustand(e), e ? e->grund : "", (long long)(s.ms - t0));
    s.m.keine_quittung = false;

    // Durchsicht: /api/v1/system ohne Plattform-Info hat keinen Brückenblock (pruefstand wie bisher)
    PRUEFE(s.auftraege >= 8, "Sendeweg nur %d-mal gerufen", s.auftraege);
    k_frei(&s);

    // Ohne Sendefreigabe: kein Sendeweg. Absicht wie bisher angenommen, nichts gesendet, scheitert an der Frist
    if (!k_neu(&s, vertrag, false)) {
        g_fehler++;
        return;
    }
    PRUEFE(absicht(&s, "web", "{\"art\":\"standby\"}", &id, g, sizeof g) == 202, "ohne Sendeweg: %s", g);
    e = abwarten(&s, id);
    PRUEFE(e && e->zustand == NA_GESCHEITERT && strstr(e->grund, "keine Bestätigung") && s.m.n_tasten == 0 &&
               s.e->z.tasten_quittiert == 0 && s.m.seite == 2,
           "ohne Sendeweg: %s „%s“, %d Tasten", zustand(e), e ? e->grund : "", s.m.n_tasten);
    // °F- und Dampf-Sperre gelten nur mit Tastenfolgen-Sendeweg
    s.m.einheit = 1;
    k_laufen(&s, 1000);
    PRUEFE(absicht(&s, "web", "{\"art\":\"soll_kaffee\",\"wert\":95}", &id, g, sizeof g) == 202,
           "ohne Sendeweg °F: %s", g);
    k_frei(&s);
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    char *vt = datei(argv[1]);
    if (!vt) {
        fprintf(stderr, "Vertrag fehlt\n");
        return 2;
    }
    teil_a();
    teil_b(vt);
    free(vt);
    printf("tasten_test: %d Prüfungen, %d Fehler\n", g_faelle, g_fehler);
    return g_fehler ? 1 : 0;
}
