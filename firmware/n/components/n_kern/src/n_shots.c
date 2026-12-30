// „Shots“ am großen Display: siehe n_shots.h.
#include "n_shots.h"

#include "n_glyphen.h"

#include <stdio.h>
#include <string.h>

// ------------------------------------------------------------------ Text
#define STRICH 0x80                     // „–“
#define VOLL 0x81                       // „★“
#define STERNE_AB 0x83                  // fünf Sterne am Stück, einer voll; +1 je weiterem vollen
#define ZEICHEN_MAX 48

static uint32_t utf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p++;
    int folge = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    if (folge) c &= 0x3Fu >> folge;
    while (folge-- && (*p & 0xC0) == 0x80) c = c << 6 | (*p++ & 0x3F);
    *s = (const char *)p;
    return c;
}

// Ein Zeichen als Code der Schrift; Rückgabe Anzahl (höchstens 3)
static int kodiert(uint32_t c, uint8_t *aus)
{
    if (c == 0x2026) return aus[0] = aus[1] = aus[2] = '.', 3;
    if (c == 0x2013 || c == 0x2014) c = STRICH;
    else if (c == 0x2605) c = VOLL;
    else if (c == 0x2019) c = '\'';
    else if (c < 0x20 || (c >= 0x7F && c < 0xA0) || c > 0xFF || c == 0xAD) c = '?';
    aus[0] = (uint8_t)c;
    return 1;
}

typedef struct { uint16_t *w; int n, max; } blatt_t;       // Pakete ab w, n gesetzt

static blatt_t blatt(uint16_t *w, int bloecke)
{
    memset(w, 0, sizeof *w * (size_t)NSH_G_WORTE(bloecke));
    w[0] = NSH_G_BEFEHL;
    w[1] = (uint16_t)(10 * bloecke);                        // immer alle: Übrige Pakete sind Null und damit unsichtbar
    return (blatt_t){w + 2, 0, 10 * bloecke};
}

static const nsh_glyphe_t *glyphe(uint8_t c) { return &NSH_GLYPHE[c - 0x20]; }

typedef enum { LINKS, MITTE, RECHTS } anker_t;

// Text auf Schriftlinie y; ist er breiter als breite Pixel, endet er mit „...“
static void setzen(blatt_t *b, nsh_stil_t stil, anker_t anker, int x, int y, int breite, const char *text)
{
    uint8_t t[ZEICHEN_MAX];
    int n = 0, weit = 0;                                    // weit in 1/8 px
    bool zu_lang = false;
    while (*text) {
        uint8_t z[3];
        const int m = kodiert(utf8(&text), z);
        for (int i = 0; i < m; i++) {
            if (n == ZEICHEN_MAX || weit + glyphe(z[i])->vor8 > 8 * breite) zu_lang = true;
            else t[n++] = z[i], weit += glyphe(z[i])->vor8;
        }
        if (zu_lang) break;
    }
    if (zu_lang) {
        const int punkte = 3 * glyphe('.')->vor8;
        while (n && (n + 3 > ZEICHEN_MAX || weit + punkte > 8 * breite || t[n - 1] == ' ')) weit -= glyphe(t[--n])->vor8;
        for (int i = 0; i < 3; i++) t[n++] = '.', weit += glyphe('.')->vor8;
    }
    int x8 = 8 * x - (anker == RECHTS ? weit : anker == MITTE ? weit / 2 : 0), frei = 0;
    for (int i = 0; i < n; i++) {
        const nsh_glyphe_t *g = glyphe(t[i]);
        if (g->b && b->n < b->max) {
            int links = (x8 + 4) / 8 + g->dx;
            if (links < frei) {                             // nie auf den Vorgänger: Manche Bildchen decken ihren Rand
                links = frei;
                if (anker == LINKS) x8 = 8 * (links - g->dx);   // der Rest rückt mit, sonst fehlt der Platz in der nächsten Lücke
            }
            uint16_t *w = b->w + 3 * b->n++;
            w[0] = (uint16_t)links;
            w[1] = (uint16_t)(y + g->dy);
            w[2] = (uint16_t)(1 + 224 * stil + t[i] - 0x20);
            frei = links + g->b;
        }
        x8 += g->vor8;
    }
}

static void stern(blatt_t *b, int rechts, int y, uint8_t code)
{
    if (b->n >= b->max) return;
    const nsh_glyphe_t *g = glyphe(code);
    uint16_t *w = b->w + 3 * b->n++;
    w[0] = (uint16_t)(rechts - g->b), w[1] = (uint16_t)(y + g->dy), w[2] = (uint16_t)(1 + 224 * NSH_GOLD + code - 0x20);
}

// ------------------------------------------------------------------ Wörter in fünf Sprachen (Reihenfolge wie n_sprache: it en de fr sv)
typedef enum {
    W_KEINE_REZEPTE, W_KEINE_SHOTS, W_AKTIV, W_FEHLER, W_GESPEICHERT, W_VOLL, W_GING_NICHT, W_AUS, W_BEWERTUNG, W_ZIEL, W_OHNE_REZEPT,
    W_VON_HAND, W_GEWICHT, W_ZEIT, W_BEIDES, W_RATIO, W_REZEPT, W_WIRKLICH,
    W_KEINE_ZWEITE, W_VERBINDET, W_NICHT_DA, W_WAAGE_AUS, W_AUFSTELLEN, W_FUELLEN, W_ERST_LEER, W_PASST_NICHT, W_UNRUHIG, W_NICHTS_DRAUF, W_ERST_VERWENDEN,
    W_UEBERNOMMEN, W_GEWOGEN, W_LAUT_REZEPT,
    W_LEER_LASSEN, W_LEEREN, W_WIEDER_AUF, W_NACHMAHLEN, W_WENIGER, W_MENGE_REZEPT, W_TAMPERN, W_KAFFEE, W_IN_TASSE,
    W_FEINER, W_GROEBER, W_MEHR, W_WENIGER_MEHL, W_AKKU, W_AKKU_TASSE, W_ANZAHL
} wort_t;
static const char *const WORT[W_ANZAHL][5] = {
    [W_KEINE_REZEPTE] = {"Nessuna ricetta", "No recipes yet", "Noch keine Rezepte", "Aucune recette", "Inga recept än"},
    [W_KEINE_SHOTS] = {"Nessuno shot", "No shots yet", "Noch keine Shots", "Aucun shot", "Inga shots än"},
    [W_AKTIV] = {"Attiva", "Active", "Aktiv", "Active", "Aktiv"},
    [W_FEHLER] = {"Non riuscito", "Failed", "Fehlgeschlagen", "Échec", "Misslyckades"},
    [W_GESPEICHERT] = {"Salvata come", "Saved as", "Gespeichert als", "Enregistrée :", "Sparat som"},
    [W_VOLL] = {"Memoria piena", "Memory full", "Speicher voll", "Mémoire pleine", "Minnet är fullt"},
    [W_GING_NICHT] = {"Non riuscito", "That did not work", "Ging nicht", "Échec", "Det gick inte"},
    [W_AUS] = {"Spenta", "Off", "Aus", "Arrêt", "Av"},
    [W_BEWERTUNG] = {"Voto", "Rating", "Bewertung", "Note", "Betyg"},
    [W_ZIEL] = {"Obiettivo", "Target", "Ziel", "Cible", "Mål"},
    [W_OHNE_REZEPT] = {"Senza ricetta", "No recipe", "Ohne Rezept", "Sans recette", "Utan recept"},
    // Womit der Bezug endet, in der Reihenfolge von nsh_waage_t.art
    [W_VON_HAND] = {"Manualmente", "Manually", "Von Hand", "À la main", "Manuellt"},
    [W_GEWICHT] = {"Peso", "Weight", "Gewicht", "Poids", "Vikt"},
    [W_ZEIT] = {"Tempo", "Time", "Zeit", "Temps", "Tid"},
    [W_BEIDES] = {"Peso / Tempo", "Weight / Time", "Gewicht / Zeit", "Poids / Temps", "Vikt / Tid"},
    [W_RATIO] = {"Brew ratio", "Brew ratio", "Brew Ratio", "Brew ratio", "Brew ratio"},
    [W_REZEPT] = {"Ricetta", "Recipe", "Rezept", "Recette", "Recept"},      // Name eines neuen: „Rezept 1“
    [W_WIRKLICH] = {"Sicuro?", "Sure?", "Wirklich?", "Vraiment ?", "Säkert?"},     // auf der Taste „Löschen“
    // Seite „Dosis“: höchstens 23 Zeichen ohne Leerzeichen, 280 px
    [W_KEINE_ZWEITE] = {"Nessuna seconda bilancia", "No second scale", "Keine zweite Waage", "Pas de deuxième balance", "Ingen andra våg"},
    [W_VERBINDET] = {"Connessione...", "Connecting...", "Verbindet...", "Connexion...", "Ansluter..."},
    [W_NICHT_DA] = {"Bilancia irraggiungibile", "Scale not reachable", "Waage nicht erreichbar", "Balance injoignable", "Vågen kan inte nås"},
    [W_WAAGE_AUS] = {"Bilancia spenta: tocca", "Scale off: tap here", "Waage aus: antippen", "Balance éteinte : touchez", "Vågen av: tryck här"},
    [W_AUFSTELLEN] = {"Appoggia il portafiltro", "Put the portafilter on", "Siebträger daraufstellen", "Posez le porte-filtre", "Ställ på portafiltern"},
    [W_FUELLEN] = {"Riempi il portafiltro", "Fill the portafilter", "Siebträger füllen", "Remplissez-le de café", "Fyll portafiltern"},
    [W_ERST_LEER] = {"Prima pesalo vuoto", "Weigh it empty first", "Siebträger leer wiegen", "Pesez-le d'abord vide", "Väg den tom först"},
    [W_PASST_NICHT] = {"Non adatta alla ricetta", "Does not fit the recipe", "Passt nicht zum Rezept", "Hors de la recette", "Passar inte receptet"},
    [W_UNRUHIG] = {"Non ancora stabile", "Not steady yet", "Noch nicht ruhig", "Pas encore stable", "Inte stilla än"},
    [W_NICHTS_DRAUF] = {"Bilancia vuota", "Nothing on the scale", "Nichts auf der Waage", "Rien sur la balance", "Inget på vågen"},
    [W_ERST_VERWENDEN] = {"Prima usa la ricetta", "Use the recipe first", "Erst Rezept verwenden", "Activez la recette d'abord", "Använd receptet först"},
    [W_UEBERNOMMEN] = {"Applicata", "Applied", "Übernommen", "Appliquée", "Sparad"},
    [W_GEWOGEN] = {"pesata", "weighed", "gewogen", "pesée", "vägd"},
    [W_LAUT_REZEPT] = {"da ricetta", "from recipe", "laut Rezept", "de la recette", "från recept"},
    // Geführter Kaffee: die kleine Zeile über der Anweisung, höchstens 280 px
    [W_LEER_LASSEN] = {"Lasciarla vuota", "Leave it empty", "Bitte leer lassen", "La laisser vide", "Lämna den tom"},
    [W_LEEREN] = {"Il portafiltro vuoto", "The empty portafilter", "Leeren Siebträger", "Le porte-filtre vide", "Den tomma portafiltern"},
    [W_WIEDER_AUF] = {"Poi riappoggiarlo", "Then put it back on", "Danach wieder auflegen", "Puis le reposer", "Ställ sedan tillbaka"},
    [W_NACHMAHLEN] = {"Aggiungere caffè", "Add some coffee", "Etwas nachmahlen", "Ajouter du café", "Mal lite till"},
    [W_WENIGER] = {"Togliere caffè", "Take some out", "Etwas herausnehmen", "Enlever du café", "Ta bort lite"},
    [W_MENGE_REZEPT] = {"Dose della ricetta", "Dose from the recipe", "Menge aus dem Rezept", "Dose de la recette", "Mängd från receptet"},
    [W_TAMPERN] = {"Pressare e agganciare", "Tamp and lock in", "Tampern und einspannen", "Tasser et verrouiller", "Tampa och sätt i"},
    [W_KAFFEE] = {"Caffè", "Coffee", "Kaffee", "Café", "Kaffe"},
    [W_IN_TASSE] = {"In tazza", "In the cup", "In der Tasse", "Dans la tasse", "I koppen"},
    // Nach dem Bezug, in der Reihenfolge von nsh_shot_t.hinweis: höchstens 17 Zeichen ohne Leerzeichen, 200 px
    [W_FEINER] = {"Macina più fine", "Grind finer", "Feiner mahlen", "Moudre plus fin", "Mal finare"},
    [W_GROEBER] = {"Macina più grosso", "Grind coarser", "Gröber mahlen", "Moudre plus gros", "Mal grövre"},
    [W_MEHR] = {"Più caffè", "More coffee", "Mehr Kaffeemehl", "Plus de café", "Mer kaffe"},
    [W_WENIGER_MEHL] = {"Meno caffè", "Less coffee", "Weniger Kaffeemehl", "Moins de café", "Mindre kaffe"},
    // Geführter Kaffee, ganz unten: höchstens 280 px
    [W_AKKU] = {"Batteria bilancia quasi scarica", "Scale battery almost empty", "Akku der Waage fast leer", "Batterie balance presque vide", "Vågens batteri nästan tomt"},
    [W_AKKU_TASSE] = {"Batteria sotto la tazza scarica", "Cup scale battery almost empty", "Akku unter der Tasse fast leer", "Batterie sous la tasse faible", "Koppvågen: lågt batteri"},
};
static const char *wort(const nsh_lage_t *l, wort_t w) { return WORT[w][l->sprache < 5 ? l->sprache : 2]; }

static const char *hinweis_wort(const nsh_lage_t *l, uint8_t h) { return h && h <= W_WENIGER_MEHL - W_FEINER + 1 ? wort(l, (wort_t)(W_FEINER + h - 1)) : NULL; }
static const char *ende_wort(const nsh_lage_t *l, uint8_t art) { return wort(l, (wort_t)(W_VON_HAND + (art <= W_RATIO - W_VON_HAND ? art : 0))); }

#define HINWEIS_ZEICHEN 17              // der längste Hinweis: ganz oder gar nicht
// meldung
enum { M_KEINE = 0, M_VOLL, M_GING_NICHT, M_NEU_VOLL, M_NEU_NICHT };   // M_NEU_*: auf der Liste, die anderen auf 31 und 33

// ------------------------------------------------------------------ Formate
static void zahl_komma(char *aus, size_t max, const nsh_lage_t *l, unsigned zehntel)
{
    if (zehntel % 10) snprintf(aus, max, "%u%c%u", zehntel / 10, l->sprache == 1 ? '.' : ',', zehntel % 10);
    else snprintf(aus, max, "%u", zehntel / 10);
}

// Gramm: unter 100 mit fest einer Stelle oder ohne „,0“, darüber ganze
static void gramm(char *aus, size_t max, const nsh_lage_t *l, unsigned dg, bool fest)
{
    if (dg >= 1000) snprintf(aus, max, "%u", (dg + 5) / 10);
    else if (fest) snprintf(aus, max, "%u%c%u", dg / 10, l->sprache == 1 ? '.' : ',', dg % 10);
    else zahl_komma(aus, max, l, dg);
}

static bool verhaeltnis(char *aus, size_t max, const nsh_lage_t *l, unsigned dg, unsigned dosis)
{
    const unsigned v = dosis ? (dg * 10 + dosis / 2) / dosis : 1000;
    if (v < 1000) snprintf(aus, max, "1 : %u%c%u", v / 10, l->sprache == 1 ? '.' : ',', v % 10);
    return v < 1000;
}

static void grad(char *aus, size_t max, const nsh_lage_t *l, uint8_t c)
{
    if (!c) snprintf(aus, max, "–");
    else snprintf(aus, max, "%u °%c", l->fahrenheit ? (unsigned)((c * 9 + 2) / 5 + 32) : c, l->fahrenheit ? 'F' : 'C');
}

static void zeitpunkt(char *aus, size_t max, bool uhr, uint8_t tag, uint8_t monat, uint8_t stunde, uint8_t minute, uint32_t nr)
{
    if (uhr) snprintf(aus, max, "%02u.%02u. %02u:%02u", tag % 100u, monat % 100u, stunde % 100u, minute % 100u);
    else snprintf(aus, max, "Shot %u", (unsigned)nr);
}

// ------------------------------------------------------------------ Inhalte
#define RAND_L 20                       // Texte zwischen 20 und 300
#define RAND_R 300
#define NEU_AB 434                      // „Neues Rezept“ im Seitenbild: ab hier bis zum unteren Rand
#define NEU_Y 461
#define FRAGE_MS 5000                   // so lange steht auf „Löschen“ „Wirklich?“
#define DOPPELT_MS 800                  // die Frage steht nach rund 250 ms: Nur wer sie gesehen hat, löscht. Zählt ab dem letzten Tipp
#define ZEILE_Y(i) (148 + 52 * (i))     // Schriftlinie der Listenzeile
#define MARKE_R 278                     // „Aktiv“ endet hier, dahinter „★“ für Standard
#define DAUER_X 126                     // Verlauf: Sekunden und Gramm beginnen in jeder Zeile gleich
#define GRAMM_X 170
#define WERT_X 156                      // Werte auf „Rezept“
#define WERT_Y(i) (136 + 33 * (i))      // wie die Wörter davor im Seitenbild
#define FEHLER_Y 297                    // zwischen der letzten Zeile und den Tasten

static int breite8(const char *text)
{
    int b = 0;
    while (*text) {
        uint8_t z[3];
        const int m = kodiert(utf8(&text), z);
        for (int i = 0; i < m; i++) b += glyphe(z[i])->vor8;
    }
    return b;
}

// „Neues Rezept“ steht im Seitenbild. Wo es das nicht gibt, liegt leere Fläche darüber und, wenn nötig, der Grund
static void bau_neu(nsh_t *s, const nsh_lage_t *l, blatt_t *b)
{
    memset(s->neu, 0, sizeof s->neu);
    const bool nein = s->meldung == M_NEU_VOLL || s->meldung == M_NEU_NICHT;
    if (l->da && !s->verlauf && !l->voll && !nein) return;
    nsh_kopie(s->neu, NSH_WAAGE_SEITE + 1, 0, 0, 319, 479 - NEU_AB, NEU_AB);
    if (l->da && !s->verlauf) setzen(b, nein ? NSH_GOLD : NSH_GRAU, MITTE, 160, NEU_Y, RAND_R - RAND_L, wort(l, s->meldung == M_NEU_NICHT ? W_GING_NICHT : W_VOLL));
}

static int bau_liste(nsh_t *s, const struct nsh_umgebung *u)
{
    const nsh_lage_t *l = u->l;
    nsh_zeile_t z[NSH_ZEILEN];
    memset(z, 0, sizeof z);
    blatt_t b = blatt(s->liste, NSH_BL_LISTE);
    memset(s->schalter, 0, sizeof s->schalter);
    memset(s->zeile, 0, sizeof s->zeile);
    bau_neu(s, l, &b);                       // zuerst: Die Meldung bleibt ganz, auch wenn die Zeilen alle Pakete brauchen
    int n = u->a->liste && l->da ? u->a->liste(u->a->ctx, s->verlauf, s->blatt * NSH_ZEILEN, z) : 0;
    if (n < 0) return n;
    const int blaetter = n > 0 ? (n + NSH_ZEILEN - 1) / NSH_ZEILEN : 1;
    if (s->blatt >= blaetter) {
        s->blatt = (uint8_t)(blaetter - 1);
        memset(z, 0, sizeof z);
        n = u->a->liste(u->a->ctx, s->verlauf, s->blatt * NSH_ZEILEN, z);
    }
    if (n < 0) return n;                     // nicht gelesen: nichts behaupten
    char t[96];
    if (!n) setzen(&b, NSH_TEXT, LINKS, RAND_L, ZEILE_Y(0), RAND_R - RAND_L, wort(l, s->verlauf ? W_KEINE_SHOTS : W_KEINE_REZEPTE));
    for (int i = 0; i < NSH_ZEILEN && s->blatt * NSH_ZEILEN + i < n; i++) {
        const int y = ZEILE_Y(i);
        s->zeile[i] = z[i].id;
        if (s->verlauf) {
            zeitpunkt(t, sizeof t, z[i].uhr, z[i].tag, z[i].monat, z[i].stunde, z[i].minute, z[i].id);
            setzen(&b, NSH_TEXT, LINKS, RAND_L, y, DAUER_X - RAND_L, t);
            snprintf(t, sizeof t, "%u s", z[i].dauer_s);
            setzen(&b, NSH_TEXT, LINKS, DAUER_X, y, 60, t);
            if (z[i].dg) {
                const int ab = DAUER_X + (breite8(t) + 7) / 8 + 6;       // ab 100 s rückt das Gewicht nach
                snprintf(t, sizeof t, "%u g", (z[i].dg + 5u) / 10);
                setzen(&b, NSH_TEXT, LINKS, ab > GRAMM_X ? ab : GRAMM_X, y, 60, t);
            }
            if (z[i].sterne >= 1 && z[i].sterne <= 5) stern(&b, RAND_R, y, (uint8_t)(STERNE_AB + z[i].sterne - 1));
            continue;
        }
        // Der Name hat Platz bis zur Marke; sie bleibt immer ganz
        const char *m = z[i].aktiv ? wort(l, W_AKTIV) : "";
        const int bis = m[0] ? MARKE_R - (breite8(m) + 7) / 8 - 10 : z[i].standard ? MARKE_R : RAND_R;
        setzen(&b, NSH_TEXT, LINKS, RAND_L, y, bis - RAND_L, z[i].id == NSH_OHNE_REZEPT ? wort(l, W_OHNE_REZEPT) : z[i].name);
        setzen(&b, NSH_GOLD, RECHTS, MARKE_R, y, MARKE_R - RAND_L, m);
        if (z[i].standard) stern(&b, RAND_R, y, VOLL);
    }
    if (blaetter > 1) {                 // bei nur einer Seite steht nichts da, auch keine Pfeile
        snprintf(t, sizeof t, "%d / %d", s->blatt + 1, blaetter);
        setzen(&b, NSH_GRAU, MITTE, 160, 415, 80, t);
    }
    s->schalter[0] = (uint16_t)(s->verlauf ? 2 : 1);              // Strich unter Rezepte oder Verlauf
    s->schalter[1] = (uint16_t)((s->blatt > 0 ? 1 : 0) | (s->blatt + 1 < blaetter ? 2 : 0));
    return n;
}

// Der Zustand steht auf der Taste, die man drückt: je geltendem Zustand eine deckende Kopie, lückenlos hintereinander
static void knopf(nsh_t *s, nsh_knopf_t k, uint8_t sprache)
{
    static const uint16_t Y[] = NSH_KNOPF_Y;
    const uint16_t oben = (uint16_t)(NSH_KNOPF_H * (sprache < 5 ? sprache : 2));
    const uint16_t p[8] = {(uint16_t)(NSH_KNOPF_SEITE + k), 0, oben, 319, (uint16_t)(oben + NSH_KNOPF_H - 1), 0, Y[k], 0xFF00};
    s->knoepfe[0] = NSH_G_KOPIE;
    memcpy(s->knoepfe + 2 + 7 * s->knoepfe[1]++, p, sizeof p);
}

static void bau_rezept(nsh_t *s, const struct nsh_umgebung *u)
{
    const nsh_lage_t *l = u->l;
    blatt_t bl = blatt(s->rezept_g, NSH_BL_REZEPT);
    memset(s->knoepfe, 0, sizeof s->knoepfe);         // ohne Zustand bleibt alles Null, wie bei der Leiste
    nsh_rezept_t r;
    memset(&r, 0, sizeof r);
    s->gezeigt = 0;
    if (!u->a->rezept || !u->a->rezept(u->a->ctx, s->rezept, &r)) return;
    s->gezeigt = r.id;
    char t[96], a[16], b[16];
    int n;
    setzen(&bl, r.id ? NSH_TEXT : NSH_GRAU, LINKS, RAND_L, 96, RAND_R - RAND_L, r.id ? r.name : wort(l, W_OHNE_REZEPT));
    grad(t, sizeof t, l, r.kaffee);
    setzen(&bl, NSH_TEXT, LINKS, WERT_X, WERT_Y(0), RAND_R - WERT_X, t);
    if (r.vorbr == 2) {
        zahl_komma(a, sizeof a, l, r.vorbr_ms / 100);
        zahl_komma(b, sizeof b, l, r.pause_ms / 100);
        snprintf(t, sizeof t, "%s s + %s s", a, b);
    } else {
        snprintf(t, sizeof t, "%s", r.vorbr == 1 ? wort(l, W_AUS) : "–");
    }
    setzen(&bl, NSH_TEXT, LINKS, WERT_X, WERT_Y(1), RAND_R - WERT_X, t);
    if (r.von) snprintf(t, sizeof t, "%u–%u s", r.von, r.bis);
    else snprintf(t, sizeof t, "–");
    setzen(&bl, NSH_TEXT, LINKS, WERT_X, WERT_Y(2), RAND_R - WERT_X, t);
    if (r.dosis || r.ausbeute) {
        if (r.dosis) zahl_komma(a, sizeof a, l, r.dosis);
        else snprintf(a, sizeof a, "–");
        if (r.ausbeute) zahl_komma(b, sizeof b, l, r.ausbeute);
        else snprintf(b, sizeof b, "–");
        snprintf(t, sizeof t, "%s / %s g", a, b);
    } else {
        snprintf(t, sizeof t, "–");
    }
    setzen(&bl, NSH_TEXT, LINKS, WERT_X, WERT_Y(3), RAND_R - WERT_X, t);
    // Brew Ratio samt Verhältnis, solange beides hineinpasst
    n = r.ende_art == W_RATIO - W_VON_HAND && r.ausbeute ? snprintf(t, sizeof t, "%s ", wort(l, W_RATIO)) : 0;
    const bool ratio = n && verhaeltnis(t + n, sizeof t - (size_t)n, l, r.ausbeute, r.dosis) && breite8(t) <= 8 * (RAND_R - WERT_X);
    setzen(&bl, NSH_TEXT, LINKS, WERT_X, WERT_Y(4), RAND_R - WERT_X, ratio ? t : ende_wort(l, r.ende_art));
    // Sofort beim Tippen, nicht erst, wenn alles gestellt ist. Scheitert es, heißt die Taste wieder „Verwenden“, bis es klappt
    const uint8_t anw = r.id && l->anw_id == r.id ? l->anw : NSH_A_KEINS;
    if (r.aktiv && anw != NSH_A_FEHLER) knopf(s, anw == NSH_A_WARTET ? NSH_K_WARTET : NSH_K_AKTIV, l->sprache);
    if (r.standard) knopf(s, NSH_K_STANDARD, l->sprache);
    if (!r.id) nsh_kopie(s->knoepfe, NSH_WAAGE_SEITE + 1, 0, 0, 319, NSH_KNOPF_H - 1, 362);   // „Als Standard“ gibt es hier nicht: leere Fläche
    if (!r.id) nsh_kopie_nach(s->knoepfe, NSH_WAAGE_SEITE + 1, 0, 0, 159, 47, 160, 416);     // „Löschen“ ebenso
    else if (s->frage_ms) {
        nsh_kopie_nach(s->knoepfe, NSH_WAAGE_SEITE + 1, 0, 0, 107, 27, 178, 425);            // nur die Schrift, der Rand bleibt stehen
        setzen(&bl, NSH_GOLD, MITTE, 232, 446, 108, wort(l, W_WIRKLICH));
    }
    // Als Text steht nur da, was schiefging
    if (s->meldung == M_GING_NICHT || anw == NSH_A_FEHLER)
        setzen(&bl, NSH_GOLD, LINKS, RAND_L, FEHLER_Y, RAND_R - RAND_L, wort(l, s->meldung == M_GING_NICHT ? W_GING_NICHT : W_FEHLER));
}

static void bau_shot(nsh_t *s, const struct nsh_umgebung *u)
{
    const nsh_lage_t *l = u->l;
    blatt_t bl = blatt(s->shot_g, NSH_BL_SHOT);
    memset(s->sterne, 0, sizeof s->sterne);
    nsh_shot_t x;
    memset(&x, 0, sizeof x);
    if (!s->shot || !u->a->shot || !u->a->shot(u->a->ctx, s->shot, &x)) return;
    char t[64], g[16];
    zeitpunkt(t, sizeof t, x.uhr, x.tag, x.monat, x.stunde, x.minute, s->shot);
    setzen(&bl, NSH_GRAU, LINKS, 36, 110, 248, t);
    grad(g, sizeof g, l, x.kaffee);
    if (x.kaffee) snprintf(t, sizeof t, "%u s · %s", x.dauer_s, g);
    else snprintf(t, sizeof t, "%u s", x.dauer_s);
    setzen(&bl, NSH_TEXT, LINKS, 36, 144, 248, t);
    if (x.dg) {
        gramm(g, sizeof g, l, x.dg, true);
        snprintf(t, sizeof t, "%s g", g);
        setzen(&bl, NSH_TEXT, RECHTS, 284, 144, 100, t);
    }
    for (int i = 0; i < 5; i++) s->sterne[i] = i < x.sterne ? 1 : 2;   // je Stern ein Icon, leer steht im Seitenbild
    const char *zeile = x.gespeichert;              // eine Zeile unter dem Knopf: der Name des Rezepts oder was schiefging
    if (s->meldung == M_VOLL) zeile = wort(l, W_VOLL);
    else if (s->meldung == M_GING_NICHT) zeile = wort(l, W_GING_NICHT);
    if (zeile == x.gespeichert && zeile[0]) setzen(&bl, NSH_GRAU, LINKS, RAND_L, 402, RAND_R - RAND_L, wort(l, W_GESPEICHERT));
    setzen(&bl, NSH_TEXT, LINKS, RAND_L, 434, RAND_R - RAND_L, zeile);
    const char *hin = hinweis_wort(l, x.hinweis);
    if (hin && bl.n + HINWEIS_ZEICHEN <= bl.max) setzen(&bl, NSH_GOLD, MITTE, 160, 280, 248, hin);
    // Zuletzt, was am ehesten fehlen darf: sechs Zeichen, ganz oder gar nicht
    if (x.dg && bl.n + 6 <= bl.max && verhaeltnis(t, sizeof t, l, x.dg, x.dosis_dg)) setzen(&bl, NSH_GRAU, RECHTS, 284, 110, 100, t);
}

// ------------------------------------------------------------------ Bezug mit Waage (Seite 3) und „Ende des Bezugs“ (Seite 58)
typedef struct { const nsh_glyphe_t *g; const char *zeichen; int ab; } satz_t;
static const satz_t GROSS = {NSH_GROSS, NSH_GROSS_ZEICHEN, NSH_GROSS_AB}, EINHEIT = {NSH_EINHEIT, NSH_EINHEIT_ZEICHEN, NSH_EINHEIT_AB},
                    MARKE = {NSH_MARKE, NSH_MARKE_ZEICHEN, NSH_MARKE_AB};

static int satz_breite8(const satz_t *z, const char *t)
{
    int b = 0;
    for (; *t; t++) b += z->g[strchr(z->zeichen, *t) - z->zeichen].vor8;
    return b;
}

// Zeichen einer eigenen Größe ab x8 (1/8 px); der Text enthält nur, was es im Satz gibt
static void satz_setzen(blatt_t *b, const satz_t *z, int x8, int y, const char *t)
{
    for (; *t && b->n < b->max; t++) {
        const int i = (int)(strchr(z->zeichen, *t) - z->zeichen);
        uint16_t *w = b->w + 3 * b->n++;
        w[0] = (uint16_t)((x8 + 4) / 8 + z->g[i].dx), w[1] = (uint16_t)(y + z->g[i].dy), w[2] = (uint16_t)(z->ab + i);
        x8 += z->g[i].vor8;
    }
}

void nsh_kopie_nach(uint16_t *w, int seite, int x0, int y0, int x1, int y1, int nach_x, int nach_y)
{
    const uint16_t p[8] = {(uint16_t)seite, (uint16_t)x0, (uint16_t)y0, (uint16_t)x1, (uint16_t)y1, (uint16_t)nach_x, (uint16_t)nach_y, 0xFF00};
    w[0] = NSH_G_KOPIE;
    memcpy(w + 2 + 7 * w[1]++, p, sizeof p);
}

void nsh_kopie(uint16_t *w, int seite, int x0, int y0, int x1, int y1, int nach_y) { nsh_kopie_nach(w, seite, x0, y0, x1, y1, x0, nach_y); }

static void bau_waage(nsh_t *s, const nsh_lage_t *l, const nsh_waage_t *x)
{
    memset(s->w_kopie, 0, sizeof s->w_kopie);
    memset(s->w_text, 0, sizeof s->w_text);
    if (!s->mit) return;
    // Vor dem ersten Wert und in einer langen Funkpause ein Strich und das leere Glas
    const bool gilt = s->lief ? x->misst : x->bereit;
    const unsigned netto = s->lief && gilt ? x->netto_dg : 0, zeit = s->lief ? x->zeit_s : 0;
    if (x->ziel_dg) {
        // Das Glas füllt sich im Verhältnis zum Ziel, das immer auf der Ziellinie steht
        const int unten = NSH_GLAS_Y + NSH_GLAS_H - 2, voll = unten - NSH_GLAS_Y - 2;
        unsigned hoch = (netto * (unsigned)(unten - NSH_GLAS_LINIE) + x->ziel_dg / 2u) / x->ziel_dg;
        if (hoch > (unsigned)voll) hoch = (unsigned)voll;
        nsh_kopie(s->w_kopie, NSH_WAAGE_SEITE, 0, NSH_WAAGE_AB, 319, 479, NSH_WAAGE_AB);
        if (hoch) nsh_kopie(s->w_kopie, NSH_WAAGE_SEITE + 1, NSH_GLAS_X, unten - (int)hoch, NSH_GLAS_X + NSH_GLAS_B - 1, NSH_GLAS_Y + NSH_GLAS_H - 1, unten - (int)hoch);
    } else {
        // Kein Zielgewicht: Das Glas zeigt weiter die Zeit, nur die große Zeit darüber macht Platz für beide Werte
        nsh_kopie(s->w_kopie, NSH_WAAGE_SEITE + 1, 0, 0, 319, 142, NSH_WAAGE_AB);
    }
    if (x->tasten) {
        const int oben = NSH_REIHE_H * (2 * (l->sprache < 5 ? l->sprache : 2) + (x->hand ? 1 : 0)), bis = oben + NSH_REIHE_H - 1;
        if (x->art) nsh_kopie(s->w_kopie, NSH_WAAGE_SEITE + 2, 0, oben, NSH_REIHE_TEILUNG - 1, bis, NSH_REIHE_Y);
        if (x->ziel_dg) nsh_kopie(s->w_kopie, NSH_WAAGE_SEITE + 2, NSH_REIHE_TEILUNG, oben, 319, bis, NSH_REIHE_Y);
    }
    // Feste Plätze je Angabe, das oft Geänderte zuerst: Ein neuer Wert soll nicht alle Zeichen dahinter verschieben. Nach dem Bezug ändert
    // sich nichts mehr: Mit einem Hinweis rückt alles zusammen, sonst fehlt ihm der Platz
    const char *hin = s->lief && !x->bezug ? hinweis_wort(l, x->hinweis) : NULL;
    blatt_t b = blatt(s->w_text, NSH_BL_WAAGE);
    char t[32], z[16];
    snprintf(z, sizeof z, "%u", zeit > 999 ? 999 : zeit);
    satz_setzen(&b, &GROSS, 8 * RAND_L, 143, z);
    if (!hin) b.n = 3;
    satz_setzen(&b, &EINHEIT, 8 * RAND_L + satz_breite8(&GROSS, z) + 24, 143, "s");
    if (!hin) b.n = 4;
    if (gilt) gramm(z, sizeof z, l, netto, true);
    else strcpy(z, "\x80");              // –
    const int g8 = 8 * RAND_R - satz_breite8(&EINHEIT, "g");
    satz_setzen(&b, &GROSS, g8 - (gilt ? 24 : 88) - satz_breite8(&GROSS, z), 143, z);
    if (!hin) b.n = 8;
    satz_setzen(&b, &EINHEIT, g8, 143, "g");
    if (!hin) b.n = 9;
    if (gilt && verhaeltnis(t, sizeof t, l, netto, x->dosis_dg)) setzen(&b, NSH_GRAU, RECHTS, RAND_R, 173, 100, t);
    if (!hin) b.n = 15;
    if (x->ziel_dg) {
        gramm(z, sizeof z, l, x->ziel_dg, false);
        satz_setzen(&b, &MARKE, 8 * (NSH_GLAS_X + NSH_GLAS_B + 3), NSH_GLAS_LINIE + 6, z);
        if (x->tasten) {
            if (!hin) b.n = 19;
            snprintf(t, sizeof t, "%s g", z);
            setzen(&b, NSH_TEXT, MITTE, 228, NSH_REIHE_Y + 30, 70, t);
        }
    }
    if (hin) {                           // an der Stelle des Zeitziels, das jetzt keiner mehr braucht
        setzen(&b, NSH_GOLD, LINKS, RAND_L, 173, 200, hin);
        return;
    }
    b.n = 24;
    snprintf(t, sizeof t, "%s %u–%u s", wort(l, W_ZIEL), l->ziel_von ? l->ziel_von : 25u, l->ziel_bis ? l->ziel_bis : 30u);
    setzen(&b, NSH_GRAU, LINKS, RAND_L, 173, 180, t);
}

static void bau_ende(nsh_t *s, const nsh_lage_t *l, const nsh_waage_t *x)
{
    memset(s->ende, 0, sizeof s->ende);
    s->ende[0] = NSH_G_BEFEHL;
    s->ende[1] = 9;
    blatt_t b = {s->ende + 2, 0, 9};
    char t[24] = "–", z[16];
    const bool ratio = x->ende_art == W_RATIO - W_VON_HAND;
    if (ratio) {
        if (!x->ende_dg || !verhaeltnis(t, sizeof t, l, x->ende_dg, x->ende_dosis_dg)) snprintf(t, sizeof t, "–");
    } else if (x->ende_dg) {
        gramm(z, sizeof z, l, x->ende_dg, false);
        snprintf(t, sizeof t, "%s g", z);
    }
    setzen(&b, NSH_TEXT, MITTE, 228, 388, 70, t);
    snprintf(t, sizeof t, "%u s", x->ende_s);
    setzen(&b, NSH_TEXT, MITTE, 228, 440, 70, t);
    s->ende[NSH_WORTE_ENDE - 1] = (uint16_t)(x->ende_art + 1);
    blatt_t n = blatt(s->ende_wort, 1);
    setzen(&n, NSH_TEXT, LINKS, RAND_L, 388, 130, wort(l, ratio ? W_RATIO : W_GEWICHT));
}

// ------------------------------------------------------------------ „Dosis“ (Seite 59)
#define D_KNOPF_Y 192                   // „Übernehmen“ im Seitenbild samt Rand
#define D_KNOPF_H 56
#define D_STATUS_Y 226
#define D_MELDUNG_MS 3000

// Was an der Stelle der Taste steht, −1 = nichts: Dann ist die Taste zu sehen und gilt
static int dosis_status(const nsh_dosis_t *x)
{
    switch (x->lage) {
    case NWZ_S_KEINE: return W_KEINE_ZWEITE;
    case NWZ_S_WEG: return W_NICHT_DA;
    case NWZ_S_AUS: return W_WAAGE_AUS;
    default: break;
    }
    if (x->lage != NWZ_S_DA || !x->wert) return W_VERBINDET;
    if (!x->aktiv) return W_ERST_VERWENDEN;
    if (x->steht) return W_UEBERNOMMEN;
    if (x->netto_dg < 20) return x->leer_dg && x->brutto_dg > x->leer_dg / 2 ? W_FUELLEN : W_AUFSTELLEN;
    if (!x->leer_dg && x->netto_dg > 1000) return W_ERST_LEER;
    if (!x->passt) return W_PASST_NICHT;
    return x->ruhig ? -1 : W_UNRUHIG;
}

// Feste Plätze je Angabe wie im Bezug: Ein neues Gewicht verschiebt nicht alles dahinter
static void bau_dosis(nsh_t *s, const nsh_lage_t *l)
{
    const nsh_dosis_t *x = &l->dosis;
    blatt_t b = blatt(s->shot_g, NSH_BL_SHOT);
    char t[48], z[16];
    if (x->wert) gramm(z, sizeof z, l, x->netto_dg, true);
    else strcpy(z, "\x80");
    const int breit = satz_breite8(&GROSS, z), einheit = satz_breite8(&EINHEIT, "g"), ab = 8 * 160 - (breit + 24 + einheit) / 2;
    satz_setzen(&b, &GROSS, ab, 143, z);
    b.n = 4;
    satz_setzen(&b, &EINHEIT, ab + breit + (x->wert ? 24 : 88), 143, "g");
    b.n = 5;
    snprintf(t, sizeof t, "–");
    if (x->dosis_dg) gramm(z, sizeof z, l, x->dosis_dg, false), snprintf(t, sizeof t, "%s g", z);
    setzen(&b, x->gewogen ? NSH_GOLD : NSH_TEXT, MITTE, 228, 322, 70, t);
    b.n = 10;
    if (x->ziel_dg && verhaeltnis(t, sizeof t, l, x->ziel_dg, x->dosis_dg)) setzen(&b, NSH_GRAU, LINKS, 156, 370, 70, t);
    b.n = 16;
    snprintf(t, sizeof t, "–");
    if (x->ziel_dg) gramm(z, sizeof z, l, x->ziel_dg, false), snprintf(t, sizeof t, "%s g", z);
    setzen(&b, NSH_TEXT, RECHTS, RAND_R, 370, 70, t);
    b.n = 21;
    if (x->dosis_dg) setzen(&b, x->gewogen ? NSH_GOLD : NSH_GRAU, RECHTS, RAND_R, 284, 130, wort(l, x->gewogen ? W_GEWOGEN : W_LAUT_REZEPT));
    b.n = 32;
    snprintf(t, sizeof t, "–");
    if (x->leer_dg) gramm(z, sizeof z, l, x->leer_dg, false), snprintf(t, sizeof t, "%s g", z);
    setzen(&b, NSH_GRAU, LINKS, RAND_L, 450, 100, t);
    b.n = 37;
    const int st = s->d_grund ? (s->d_grund == NWZ_NICHTS_DRAUF ? W_NICHTS_DRAUF : W_UNRUHIG) : dosis_status(x);
    if (st >= 0) setzen(&b, s->d_grund || st == W_UEBERNOMMEN ? NSH_GOLD : NSH_GRAU, MITTE, 160, D_STATUS_Y, RAND_R - RAND_L, wort(l, (wort_t)st));
    if ((st < 0 || st == W_UEBERNOMMEN) && x->leer_dg && x->brutto_dg > x->netto_dg) {
        char leer[16];                  // wie viel davon der Siebträger ist
        zahl_komma(z, sizeof z, l, x->brutto_dg);
        zahl_komma(leer, sizeof leer, l, x->leer_dg);
        snprintf(t, sizeof t, "%s – %s g", z, leer);
        setzen(&b, NSH_GRAU, MITTE, 160, 176, RAND_R - RAND_L, t);
    }
    memset(s->dosis_knopf, 0, sizeof s->dosis_knopf);
    if (st >= 0) nsh_kopie(s->dosis_knopf, NSH_WAAGE_SEITE + 1, 0, 0, 319, D_KNOPF_H - 1, D_KNOPF_Y);
}

static bool dosis_gleich(const nsh_dosis_t *a, const nsh_dosis_t *b)
{
    return a->lage == b->lage && a->aktiv == b->aktiv && a->wert == b->wert && a->ruhig == b->ruhig && a->passt == b->passt && a->gewogen == b->gewogen &&
           a->steht == b->steht && a->netto_dg == b->netto_dg && a->brutto_dg == b->brutto_dg && a->leer_dg == b->leer_dg && a->dosis_dg == b->dosis_dg &&
           a->ziel_dg == b->ziel_dg;
}

static void bau_shot(nsh_t *s, const struct nsh_umgebung *u);

// Schon auf „Rezept“, damit „Dosis“ fertig dasteht, wenn das Display dorthin wechselt
static void dosis_takt(nsh_t *s, const struct nsh_umgebung *u)
{
    const bool an = u->l->da && (u->seite == NSH_S_DOSIS || u->seite == NSH_S_REZEPT), vorher = s->dosis_an;
    s->dosis_an = an;
    const bool grund = s->d_grund && (u->seite != NSH_S_DOSIS || u->jetzt_ms - s->d_ms >= D_MELDUNG_MS);
    if (grund) s->d_grund = NWZ_OK;
    if (!an) {
        if (vorher) bau_shot(s, u);
        return;
    }
    if (vorher && !grund && s->d_sprache == u->l->sprache && dosis_gleich(&s->dosis, &u->l->dosis)) return;
    s->dosis = u->l->dosis, s->d_sprache = u->l->sprache;
    bau_dosis(s, u->l);
}

// Seite 99: jede Zeile hat feste Plätze, ein Tipp ändert so nur die Zeichen seiner Zeile
static void bau_werte(nsh_t *s, const nsh_lage_t *l)
{
    static const int AB[NSH_W_ANZAHL + 1] = NSH_WERTE_AB;
    const nsh_stellen_t *x = &l->stellen;
    blatt_t b = blatt(s->werte, NSH_BL_WERTE);
    for (int i = 0; i < NSH_W_ANZAHL; i++) {
        const unsigned w = x->w[i];
        char z[16], t[24] = "–";
        if (x->weg) (void)0;            // gelöscht, während es offen ist: nichts zeigen, was für ein anderes gälte
        else if (i == NSH_W_VORBR && !w) snprintf(t, sizeof t, "%s", wort(l, W_AUS));
        else if (!w || (i == NSH_W_PAUSE && !x->w[NSH_W_VORBR])) (void)0;
        else if (i == NSH_W_KAFFEE) grad(t, sizeof t, l, (uint8_t)w);
        else if (i == NSH_W_VON || i == NSH_W_BIS) snprintf(t, sizeof t, "%u s", w);
        else if (i == NSH_W_DOSIS || i == NSH_W_AUSBEUTE) gramm(z, sizeof z, l, w, false), snprintf(t, sizeof t, "%s g", z);
        else zahl_komma(z, sizeof z, l, w / 100), snprintf(t, sizeof t, "%s s", z);
        b.n = AB[i], b.max = AB[i + 1];
        setzen(&b, NSH_TEXT, MITTE, 228, 126 + 48 * i, 70, t);
    }
    b.n = NSH_WERTE_ENDE, b.max = NSH_WERTE_NAME;
    setzen(&b, NSH_GRAU, RECHTS, 276, 126 + 48 * NSH_W_ANZAHL, 130, x->weg ? "–" : ende_wort(l, x->ende_art));
    b.n = NSH_WERTE_NAME, b.max = 10 * NSH_BL_WERTE;
    if (x->weg) return;
    setzen(&b, x->name[0] ? NSH_GOLD : NSH_GRAU, MITTE, 160, 86, RAND_R - RAND_L, x->name[0] ? x->name : wort(l, W_OHNE_REZEPT));
}

static void werte_takt(nsh_t *s, const nsh_lage_t *l)
{
    if (s->st_gueltig && s->st_sprache == l->sprache && s->st_fahrenheit == l->fahrenheit &&
        s->stellen.ende_art == l->stellen.ende_art && s->stellen.weg == l->stellen.weg &&
        !memcmp(s->stellen.w, l->stellen.w, sizeof l->stellen.w) && !strcmp(s->stellen.name, l->stellen.name)) return;
    s->st_gueltig = s->st_neu = true;
    s->st_sprache = l->sprache, s->st_fahrenheit = l->fahrenheit;
    s->stellen = l->stellen;
    bau_werte(s, l);
}

static bool waage_gleich(const nsh_waage_t *a, const nsh_waage_t *b)
{
    return a->bezug == b->bezug && a->da == b->da && a->bereit == b->bereit && a->weg == b->weg && a->misst == b->misst && a->hand == b->hand && a->tasten == b->tasten &&
           a->art == b->art && a->zeit_s == b->zeit_s && a->netto_dg == b->netto_dg && a->ziel_dg == b->ziel_dg &&
           a->dosis_dg == b->dosis_dg && a->ende_art == b->ende_art && a->ende_dg == b->ende_dg && a->ende_s == b->ende_s &&
           a->ende_dosis_dg == b->ende_dosis_dg && a->hinweis == b->hinweis;
}

// Bis der Bezug wirklich läuft, steht alles auf null: Zeit und Gewicht des vorigen gehören nicht mehr hierher. Danach bleibt sein
// Ergebnis mit dem Ziel stehen, mit dem er lief, solange die Seite steht.
// Mit oder ohne Waage entscheidet der Hebel, denn sie geht oft erst mit ihm an: Der Bezug springt danach höchstens einmal um, wenn sicher
// ist, dass kein Gewicht mehr kommt (n_waage.c gibt den Nullwert nach NWG_WARTE_MS auf). Eine Funkpause ändert daran nichts
static void waage_takt(nsh_t *s, const struct nsh_umgebung *u)
{
    nsh_waage_t x = u->l->waage;
    const bool vorher = s->lief, mit = s->mit;
    if (u->seite != NSH_S_BEZUG || !s->lief || (x.bezug && !s->waage.bezug)) s->mit = x.da;
    if (x.bezug && x.weg) s->mit = false;
    if (u->seite != NSH_S_BEZUG) s->lief = false;
    else if (x.bezug) s->lief = true;
    if (s->lief && vorher && !x.bezug) x.hand = s->waage.hand, x.art = s->waage.art, x.ziel_dg = s->waage.ziel_dg, x.dosis_dg = s->waage.dosis_dg;
    if (s->w_gueltig && vorher == s->lief && mit == s->mit && s->w_sprache == u->l->sprache && waage_gleich(&s->waage, &x) &&
        s->w_von == u->l->ziel_von && s->w_bis == u->l->ziel_bis) return;
    s->waage = x;
    s->w_gueltig = true;
    s->w_sprache = u->l->sprache, s->w_von = u->l->ziel_von, s->w_bis = u->l->ziel_bis;
    bau_waage(s, u->l, &x);
    bau_ende(s, u->l, &x);
}

// ------------------------------------------------------------------ Geführter Kaffee nach Brew Ratio (über Seite 26)
#define BR_BILD_Y 56                    // das Bild ist 160 hoch, das Zeichen darin beginnt 28 tiefer
#define BR_KLEIN_Y 224
#define BR_TEXT_Y 239
#define BR_ZAHL_Y 176                   // Schriftlinie des Gewichts
#define BR_KNOPF_Y 424
#define BR_WAHL_Y 374                   // − und +, die Ringe reichen von 380 bis 416: Tasten 187 und 188 der Liste darunter (y 380–427)
#define BR_WAHL_H 44
#define BR_WAHL_AB 156                  // im Streifen „Automatik“: von der linken Kante des − bis zur rechten des +
#define BR_WAHL_B 144
#define BR_AKKU_Y 452                  // wo sonst nichts steht; unter „Weiter“ gibt es die Zeile nicht
static void br_text(const nsh_brauen_t *x, int sprache, uint16_t *w)
{
    static const uint8_t SEITE[] = NSH_BRAU_TEXTE;
    const nsh_brau_t was = x->stand == NBR_WAAGE ? NSH_BR_WAAGE : x->stand == NBR_LEER ? NSH_BR_AUFLEGEN : x->stand == NBR_MAHLEN ? NSH_BR_MAHLEN
                           : x->stand == NBR_FEHLT ? NSH_BR_FEHLT : x->zu < 0 ? NSH_BR_WENIG : x->zu > 0 ? NSH_BR_VIEL : NSH_BR_WIEGEN;
    int seite, oben, hoch;
    if (x->stand == NBR_HEBEL) {        // „Hebel hoch“ gibt es schon vom Rückspülen
        const int i = NSH_SP_N * sprache + NSH_SP_HOCH;
        seite = NSH_SPUEL_TEXT + i / 10, oben = i % 10 * NSH_SPUEL_H + 6, hoch = NSH_BRAU_H;
    } else {
        const int i = NSH_BR_N * sprache + was;
        seite = SEITE[i / NSH_BRAU_JE], oben = i % NSH_BRAU_JE * NSH_BRAU_H, hoch = NSH_BRAU_H;
    }
    nsh_kopie(w, seite, 0, oben, 319, oben + hoch - 1, BR_TEXT_Y);
}

// Ziffer für Ziffer ausgeschnitten, dahinter „g“. Jede Stelle hat ihren festen Platz: Beim Wiegen springt nichts, und das Komma ändert sich
// nie. Zehntel und Einer kommen zuerst, denn nur die ersten beiden Ausschnitte schreibt die Hauptplatine in einem Zug
#define BR_STELLE 62                    // breiteste Ziffer
#define BR_KOMMA 21
#define BR_ZAHL_X 34                    // so steht „88,8 g“ mittig
static void br_gewicht(nsh_t *s, const nsh_lage_t *l, blatt_t *b, unsigned dg)
{
    if (dg > 999) dg = 999;
    const int komma = (int)(strchr(NSH_BRAU_ZEICHEN, l->sprache == 1 ? '.' : ',') - NSH_BRAU_ZEICHEN), leer = (int)strlen(NSH_BRAU_ZEICHEN);
    const struct { int i, x, b; } stelle[4] = {{(int)(dg % 10), BR_ZAHL_X + 2 * BR_STELLE + BR_KOMMA, BR_STELLE}, {(int)(dg / 10 % 10), BR_ZAHL_X + BR_STELLE, BR_STELLE},
                                               {dg < 100 ? leer : (int)(dg / 100), BR_ZAHL_X, BR_STELLE}, {komma, BR_ZAHL_X + 2 * BR_STELLE, BR_KOMMA}};
    for (int k = 0; k < 4; k++) {
        const int i = stelle[k].i, x = i % NSH_BRAU_ZAHL_JE * NSH_BRAU_ZAHL_B, y = i / NSH_BRAU_ZAHL_JE * NSH_BRAU_ZAHL_H;
        const nsh_glyphe_t *q = i < leer ? &NSH_BRAU_ZIFFER[i] : NULL;       // die Zelle nach dem letzten Zeichen ist leer
        const int breit = q ? q->b : BR_STELLE, ab = stelle[k].x + (q ? (8 * stelle[k].b - q->vor8 + 8) / 16 + q->dx : 0);
        nsh_kopie_nach(s->br_zahl, NSH_BRAU_ZAHL, x, y, x + breit - 1, y + NSH_BRAU_ZAHL_H - 1, ab, BR_ZAHL_Y - NSH_BRAU_ZAHL_LINIE);
    }
    satz_setzen(b, &EINHEIT, 8 * (BR_ZAHL_X + 3 * BR_STELLE + BR_KOMMA + 4), BR_ZAHL_Y, "g");
}

static void bau_brauen(nsh_t *s, const nsh_lage_t *l)
{
    const nsh_brauen_t *x = &s->br;
    const int sprache = l->sprache < 5 ? l->sprache : 2;
    memset(s->br_bild, 0, sizeof s->br_bild);
    memset(s->br_zahl, 0, sizeof s->br_zahl);
    blatt_t b = blatt(s->br_text, NSH_BL_BRAU);
    nsh_kopie(s->br_bild, NSH_BRAU_SEITE, 0, 0, 319, 479, 0);
    const bool zahl = x->stand == NBR_WIEGEN;
    if (!zahl) {
        const bool siebtraeger = x->stand == NBR_LEER, muehle = x->stand == NBR_MAHLEN, hebel = x->stand == NBR_HEBEL;
        const int seite = siebtraeger ? NSH_SPUEL_SEITE + NSH_SP_SIEB / 3 : hebel ? NSH_SPUEL_SEITE + NSH_SP_HOCH / 3 : NSH_BRAU_BILD;
        const int oben = NSH_SPUEL_B * (siebtraeger ? NSH_SP_SIEB % 3 : hebel ? NSH_SP_HOCH % 3 : muehle);
        nsh_kopie(s->br_bild, seite, 0, oben, 319, oben + NSH_SPUEL_B - 1, BR_BILD_Y);
    }
    br_text(x, sprache, s->br_bild);
    if (x->frei) {                      // „Weiter“, darüber − und + wie im Bezug (die rechte Hälfte des Streifens, mittig)
        nsh_kopie_nach(zahl ? s->br_bild : s->br_zahl, NSH_WAAGE_SEITE + 2, BR_WAHL_AB, 0, BR_WAHL_AB + BR_WAHL_B - 1, BR_WAHL_H - 1, 160 - BR_WAHL_B / 2, BR_WAHL_Y);
        const int oben = NSH_SPUEL_H * (2 * sprache + 1);
        nsh_kopie(s->br_bild, NSH_SPUEL_KNOPF, 0, oben, 319, oben + NSH_SPUEL_H - 1, BR_KNOPF_Y);
    }
    if (zahl) br_gewicht(s, l, &b, x->netto_dg);
    const int klein = x->stand == NBR_WAAGE ? W_LEER_LASSEN : x->stand == NBR_LEER ? W_LEEREN : x->stand == NBR_MAHLEN ? W_WIEDER_AUF
                      : x->stand == NBR_FEHLT ? W_MENGE_REZEPT : x->stand == NBR_HEBEL || (x->gewogen && !x->zu) ? W_TAMPERN : x->zu < 0 ? W_NACHMAHLEN : x->zu > 0 ? W_WENIGER : -1;
    if (klein >= 0) setzen(&b, NSH_GRAU, MITTE, 160, BR_KLEIN_Y, RAND_R - RAND_L, wort(l, (wort_t)klein));
    // Was gilt: grau laut Rezept, golden gewogen. Beim Wiegen steht oben die Menge des Rezepts, das Ziel läuft mit, sobald es passen kann
    const bool jetzt = zahl && x->passt && x->soll_dg;
    const bool fest = x->gewogen || x->hand;
    const unsigned dosis = (zahl && !x->hand) || !fest ? x->soll_dg : x->dosis_dg;
    const unsigned raus = jetzt ? (x->netto_dg * (unsigned)x->raus_dg + x->soll_dg / 2u) / x->soll_dg : fest ? x->ziel_dg : x->raus_dg;
    char t[24 + NSH_NAME_MAX], z[16];
    for (int i = 0; i < 2; i++) {
        const unsigned dg = i ? raus : dosis;
        const nsh_stil_t stil = (zahl && !x->hand ? i && (jetzt || x->gewogen) : fest) ? NSH_GOLD : NSH_GRAU;
        const int y = i ? 368 : 330;
        if (dg) gramm(z, sizeof z, l, dg, false);
        snprintf(t, sizeof t, dg ? "%s g" : "–", z);
        setzen(&b, stil, RECHTS, 299, y, 80, t);
        const int breit = (breite8(t) + 7) / 8 + 12;
        if (i) snprintf(t, sizeof t, "%s", wort(l, W_IN_TASSE));
        else if (zahl && !x->hand) snprintf(t, sizeof t, "%s %s", wort(l, W_KAFFEE), wort(l, W_LAUT_REZEPT));
        else if (x->name[0]) snprintf(t, sizeof t, "%s · %s", wort(l, W_KAFFEE), x->name);
        else snprintf(t, sizeof t, "%s", wort(l, W_KAFFEE));
        setzen(&b, NSH_TEXT, LINKS, 20, y, 279 - breit, t);
    }
    if (x->frei) setzen(&b, NSH_GRAU, MITTE, 160, BR_WAHL_Y + 30, 68, wort(l, W_KAFFEE));
    if (x->akku && !x->frei && x->stand != NBR_FEHLT) setzen(&b, NSH_GOLD, MITTE, 160, BR_AKKU_Y, RAND_R - RAND_L, wort(l, x->akku == NSH_AKKU_TASSE ? W_AKKU_TASSE : W_AKKU));
}

void nsh_brauen(nsh_t *s, const nsh_lage_t *l, bool an)
{
    const nsh_brauen_t *x = &l->brauen;
    if (!an) {
        s->br_an = false;
        return;
    }
    if (s->br_an && (!x->stand || (s->br_sprache == l->sprache && !memcmp(x, &s->br, sizeof *x)))) return;    // zu Ende: Das Letzte bleibt stehen
    s->br_an = true;
    s->br = *x;
    s->br_sprache = l->sprache;
    bau_brauen(s, l);
}

static bool gleich(const nsh_lage_t *a, const nsh_lage_t *b)
{
    return a->da == b->da && a->stand == b->stand && a->shot_nr == b->shot_nr && a->anw == b->anw && a->anw_id == b->anw_id &&
           a->sprache == b->sprache && a->fahrenheit == b->fahrenheit && a->voll == b->voll;
}

static bool neuer_shot(const nsh_t *s, const nsh_lage_t *l)
{
    return l->shot_nr && l->shot_nr != s->gesehen && l->shot_alter_s >= 0 && l->shot_alter_s < NSH_NEU_S;
}

// „Geräte“ (55): Ein eigener Name deckt den festen Text der Zeile zu und steht an seiner Stelle, in seiner Schrift. Der Schalter rechts
// und die Linie darunter bleiben
static void geraet_takt(nsh_t *s, const nsh_lage_t *l)
{
    if (!strcmp(s->g_name, l->waage_name)) return;
    snprintf(s->g_name, sizeof s->g_name, "%s", l->waage_name);
    memset(s->g_deck, 0, sizeof s->g_deck);
    memset(s->g_text, 0, sizeof s->g_text);
    if (!s->g_name[0]) return;
    nsh_kopie_nach(s->g_deck, NSH_WAAGE_SEITE + 1, 0, 0, 227, 27, 16, 219);
    blatt_t b = blatt(s->g_text, NSH_BL_GERAET);
    setzen(&b, NSH_TEXT, LINKS, 20, 238, 220, s->g_name);
}

void nsh_takt(nsh_t *s, const struct nsh_umgebung *u)
{
    geraet_takt(s, u->l);
    waage_takt(s, u);
    werte_takt(s, u->l);
    dosis_takt(s, u);
    if (s->st_neu && u->seite == NSH_S_REZEPT) {      // auf 99 geändert: ohne Rezept merkt das sonst niemand
        s->st_neu = false;
        s->gueltig = false;
    }
    if (s->frage_ms && (u->seite != NSH_S_REZEPT || u->jetzt_ms - s->frage_ms > FRAGE_MS)) s->frage_ms = 0, s->gueltig = false;
    if (u->seite != 4) s->gewaehlt = false;
    // Nicht auf den Seiten von „Shots“: Die Liste zeigt schon, womit „Shots“ aufgehen wird
    if (u->seite != NSH_S_LISTE && u->seite != NSH_S_REZEPT && u->seite != NSH_S_SHOT && u->seite != NSH_S_ZIEL && u->seite != NSH_S_ENDE && u->seite != NSH_S_DOSIS &&
        !s->gewaehlt) {
        if (s->rezept) s->rezept = 0, s->gueltig = false;       // die Wahl gilt nur unterwegs von der Liste bis „Ende des Bezugs“
        const bool verlauf = neuer_shot(s, u->l);
        if (verlauf != s->verlauf || s->blatt) {
            s->verlauf = verlauf;
            s->blatt = 0;
            s->gueltig = false;
        }
    }
    if (s->verlauf && u->seite == NSH_S_LISTE && !s->blatt) s->gesehen = u->l->shot_nr;
    if (s->gueltig && gleich(&s->stand, u->l)) return;
    if (s->fehler_ms && u->jetzt_ms - s->fehler_ms < NSH_NOCHMAL_MS) return;
    s->stand = *u->l;
    s->gueltig = true;
    if (!u->l->da) {                    // ohne Rezepte und Logbuch bleibt alles leer
        blatt(s->liste, NSH_BL_LISTE), blatt(s->rezept_g, NSH_BL_REZEPT), blatt(s->shot_g, NSH_BL_SHOT);
        memset(s->dosis_knopf, 0, sizeof s->dosis_knopf);
        memset(s->schalter, 0, sizeof s->schalter);
        memset(s->sterne, 0, sizeof s->sterne);
        memset(s->knoepfe, 0, sizeof s->knoepfe);
        memset(s->zeile, 0, sizeof s->zeile);
        bau_neu(s, u->l, NULL);
        return;
    }
    s->fehler_ms = 0;
    if (bau_liste(s, u) < 0) {
        s->fehler_ms = u->jetzt_ms;
        s->gueltig = false;                  // beim nächsten Mal noch einmal
    }
    bau_rezept(s, u);
    if (!s->dosis_an) bau_shot(s, u);
}

void nsh_uhr(uint16_t *w, bool manuell, bool gueltig, const uint16_t feld[5])
{
    memset(w, 0, 38 * sizeof *w);
    w[0] = NSH_G_BEFEHL;
    w[1] = 12;
    blatt_t b = {w + 2, 0, 12};
    for (int i = 0; i < 5; i++) {
        char t[8] = "–";
        if (gueltig || manuell) snprintf(t, sizeof t, i == 4 ? "%04u" : "%02u", (unsigned)feld[i] % 10000);
        setzen(&b, manuell ? NSH_TEXT : NSH_GRAU, manuell ? MITTE : RECHTS, manuell ? 228 : 299, 206 + 48 * i, 80, t);
    }
}

void nsh_werte(const nsh_t *s, const nsh_lage_t *l, nsh_block_t b, uint16_t *w)
{
    if (b == NSH_B_BRAU_ZAHL) {
        if (s->br_an) memcpy(w, s->br_zahl, sizeof s->br_zahl);
        return;
    }
    if (s->br_an && b < NSH_BL_BRAU) {
        memcpy(w, s->br_text + NSH_G_VP(0, b), (b ? 30 : 32) * sizeof *w);
        return;
    }
    if (b < NSH_B_SCHALTER) {           // zehn Pakete, im ersten Block davor Befehl und Anzahl
        const uint16_t *q = b < NSH_B_REZEPT ? s->liste : b < NSH_B_SHOT ? s->rezept_g : s->shot_g;
        const int i = b - (b < NSH_B_REZEPT ? NSH_B_LISTE : b < NSH_B_SHOT ? NSH_B_REZEPT : NSH_B_SHOT);
        memcpy(w, q + NSH_G_VP(0, i), (i ? 30 : 32) * sizeof *w);
        return;
    }
    if (b >= NSH_B_GERAET_TEXT && b < NSH_B_WAAGE) {
        const int i = b - NSH_B_GERAET_TEXT;
        memcpy(w, s->g_text + NSH_G_VP(0, i), (i ? 30 : 32) * sizeof *w);
        return;
    }
    if (b >= NSH_B_WAAGE_TEXT && b < NSH_B_ENDE) {
        const int i = b - NSH_B_WAAGE_TEXT;
        memcpy(w, s->w_text + NSH_G_VP(0, i), (i ? 30 : 32) * sizeof *w);
        return;
    }
    if (b >= NSH_B_WERTE) {
        const int i = b - NSH_B_WERTE;
        memcpy(w, s->werte + NSH_G_VP(0, i), (i ? 30 : 32) * sizeof *w);
        return;
    }
    switch (b) {
    case NSH_B_GERAET: memcpy(w, s->g_deck, sizeof s->g_deck); return;
    case NSH_B_WAAGE: memcpy(w, s->w_kopie, sizeof s->w_kopie); return;
    case NSH_B_ENDE: memcpy(w, s->ende, sizeof s->ende); return;
    case NSH_B_SCHALTER: memcpy(w, s->schalter, sizeof s->schalter); return;
    case NSH_B_KNOEPFE: memcpy(w, s->knoepfe, sizeof s->knoepfe); return;
    case NSH_B_DOSIS_KNOPF: memcpy(w, s->dosis_knopf, sizeof s->dosis_knopf); return;
    case NSH_B_ENDE_WORT: memcpy(w, s->ende_wort, sizeof s->ende_wort); return;
    case NSH_B_NEU: memcpy(w, s->neu, sizeof s->neu); return;
    case NSH_B_STERNE: memcpy(w, s->sterne, sizeof s->sterne); return;
    case NSH_B_ZIEL:
        // 0 steht für 25 bzw. 30: unbekannt und „ohne ESP“ sehen gleich aus
        {
            const unsigned von = l->ziel_von ? l->ziel_von : 25, bis = l->ziel_bis ? l->ziel_bis : 30;
            // Linien, Band und Marken liegen nur für von 15–27 und bis 28–45 im Satz (mehr Elemente passen auf Seite 3
            // nicht). Außerhalb verschwinden beide, nie nur eine; die Zahlen aus den Ziffern stimmen immer
            const bool linien = von >= 15 && von <= 27 && bis >= 28 && bis <= 45;
            w[0] = (uint16_t)(linien ? (int)von - 25 : 100);
            w[1] = (uint16_t)(linien ? (int)bis - 30 : 100);
            w[2] = (uint16_t)(von / 10 % 10 + 1), w[3] = (uint16_t)(von % 10 + 1);    // Ziffern + 1 für die großen Zahlen (99)
            w[4] = (uint16_t)(bis / 10 % 10 + 1), w[5] = (uint16_t)(bis % 10 + 1);
        }
        return;
    case NSH_B_LEISTE:
        // Ausgeschaltet bleibt der ganze Block Null: Schon ein Paket aus Nullen kopierte einen Punkt von Seite 0
        if (l->da && l->taste) {
            const uint16_t oben = (uint16_t)(NSH_LEISTE_H * (l->sprache < 5 ? l->sprache : 2));
            const uint16_t kopie[NSH_WORTE_LEISTE] = {NSH_G_KOPIE, 1, NSH_LEISTE_SEITE, 0, oben, 319, (uint16_t)(oben + NSH_LEISTE_H - 1),
                                                      0, NSH_LEISTE_Y, 0xFF00};
            memcpy(w, kopie, sizeof kopie);
        }
        if (l->gesenkt) {                   // „Aufwärmen“, wo sonst „Start“ liegt
            const int oben = NSH_HAUPT_H * (l->sprache < 5 ? l->sprache : 2);
            nsh_kopie_nach(w, NSH_GESENKT_SEITE, NSH_HAUPT_X, oben, NSH_HAUPT_X + NSH_HAUPT_B - 1, oben + NSH_HAUPT_H - 1, NSH_HAUPT_X, NSH_HAUPT_Y);
        } else if (l->brauen.start) {
            static const uint16_t ort[5][2] = NSH_HAUPT_ORT;
            const uint16_t *o = ort[l->sprache < 5 ? l->sprache : 2];
            nsh_kopie_nach(w, o[0], NSH_HAUPT_X, o[1], NSH_HAUPT_X + NSH_HAUPT_B - 1, o[1] + NSH_HAUPT_H - 1, NSH_HAUPT_X, NSH_HAUPT_Y);
        }
        return;
    default: return;
    }
}

// ------------------------------------------------------------------ Tasten
uint8_t nsh_taste(nsh_t *s, const struct nsh_umgebung *u, uint16_t code, bool *erledigt)
{
    const nsh_anbindung_t *a = u->a;
    const nsh_lage_t *l = u->l;
    *erledigt = (code >= NSH_T_LOESCHEN && code <= NSH_T_WAAGE_AN) || (code >= NSH_T_REZEPTE && code <= NSH_T_STANDARD && code != NSH_T_TASTE_AN && code != 189 && code != 195) ||
                (code >= NSH_T_WERT && code < NSH_T_WERT + 2 * NSH_W_ANZAHL) || (code >= NSH_T_AUTOMATIK && code < NSH_T_ENDE_ZIEL + 4);
    if (!*erledigt) return 0;
    if (code == NSH_T_VERHAELTNIS) {
        if (u->seite == NSH_S_ENDE && a->ende_art) a->ende_art(a->ctx, W_RATIO - W_VON_HAND);
        return 0;
    }
    if (code >= NSH_T_NEHMEN && code <= NSH_T_WAAGE_AN) {
        if (u->seite != NSH_S_DOSIS) return 0;
        if (code == NSH_T_NEHMEN) {     // gilt nur, was auch zu sehen ist
            if (!s->d_grund && dosis_status(&l->dosis) < 0 && a->dosis_nehmen) a->dosis_nehmen(a->ctx);
        } else if (code == NSH_T_WAAGE_AN) {
            if (a->dosis_an) a->dosis_an(a->ctx);
        } else if (a->dosis_leer && l->dosis.lage == NWZ_S_DA && l->dosis.wert) {
            s->d_grund = a->dosis_leer(a->ctx);
            s->d_ms = u->jetzt_ms;
            s->dosis_an = false;        // neu rechnen
        }
        return 0;
    }
    if (u->seite == NSH_S_DOSIS && (code == NSH_T_WERT || code == NSH_T_WERT + 1)) {
        if (l->dosis.aktiv && a->dosis) a->dosis(a->ctx, code == NSH_T_WERT ? -1 : 1);
        return 0;
    }
    if (code >= NSH_T_WERT) {           // aus dem Menü geöffnet, meldet die Hauptplatine für 99 weiter 4
        if ((u->seite == NSH_S_ZIEL || u->seite == 4) && a->wert) a->wert(a->ctx, (nsh_wert_t)((code - NSH_T_WERT) / 2), (code - NSH_T_WERT) % 2 ? 1 : -1);
        return 0;
    }
    if (code >= NSH_T_AUTOMATIK) {
        // Im Bezug zählt nur, was auch zu sehen ist: eine Taste im leeren Feld schaltet nichts
        const nsh_waage_t *x = &l->waage;
        const bool sichtbar = u->seite == NSH_S_BEZUG && s->lief && x->bezug && x->tasten && s->mit;
        if (code == NSH_T_AUTOMATIK) {
            if (sichtbar && x->art && a->von_hand) a->von_hand(a->ctx);
        } else if (code < NSH_T_ENDE) {
            if (sichtbar && x->ziel_dg && a->gramm) a->gramm(a->ctx, code == NSH_T_GRAMM ? -1 : 1);
        } else if (u->seite == NSH_S_ENDE) {
            if (code < NSH_T_ENDE_ZIEL) {
                if (a->ende_art) a->ende_art(a->ctx, code - NSH_T_ENDE);
            } else if (a->ende_ziel) {
                a->ende_ziel(a->ctx, code >= NSH_T_ENDE_ZIEL + 2, (code - NSH_T_ENDE_ZIEL) % 2 ? 1 : -1);
            }
        }
        return 0;
    }
    uint8_t seite = 0;
    bool neu = true;
    s->meldung = M_KEINE;
    const int64_t frage = s->frage_ms;
    s->frage_ms = 0;
    if (code == NSH_T_LEISTE || code == NSH_T_MENUE || code == NSH_T_MENUE_REZEPTE) {
        if (code == NSH_T_LEISTE ? u->seite != 2 || !(l->da && l->taste) : u->seite != 4) return 0;
        s->verlauf = code == NSH_T_LEISTE ? neuer_shot(s, l) : code == NSH_T_MENUE;
        s->gewaehlt = code != NSH_T_LEISTE;
        s->blatt = 0;
        seite = NSH_S_LISTE;
    } else if (code == NSH_T_REZEPTE || code == NSH_T_VERLAUF) {
        s->verlauf = code == NSH_T_VERLAUF;
        s->blatt = 0;
    } else if (code == NSH_T_ZURUECK_BLATT) {
        if (s->blatt) s->blatt--;
    } else if (code == NSH_T_WEITER_BLATT) {
        if (s->schalter[1] & 2) s->blatt++;
    } else if (code >= NSH_T_ZEILE && code < NSH_T_ZEILE + NSH_ZEILEN) {
        const uint32_t id = s->zeile[code - NSH_T_ZEILE];
        if (!id) return 0;              // leere Zeile: nichts öffnen
        if (s->verlauf) s->shot = id, seite = NSH_S_SHOT;
        else s->rezept = id == NSH_OHNE_REZEPT ? 0 : id, seite = NSH_S_REZEPT;
    } else if (code == NSH_T_NEU) {
        if (u->seite != NSH_S_LISTE || s->verlauf || !l->da || l->voll || !a->neu) return 0;
        s->rezept = 0;                  // es beginnt mit dem, was gerade gilt, nicht mit dem zuletzt angesehenen
        uint32_t id = 0;
        const int st = a->neu(a->ctx, wort(l, W_REZEPT), &id);
        if (st == 200 || st == 201) s->rezept = id, seite = NSH_S_REZEPT;
        else s->meldung = st == 409 ? M_NEU_VOLL : M_NEU_NICHT;
    } else if (code == NSH_T_VERWENDEN) {
        if (s->gezeigt && a->verwenden && !a->verwenden(a->ctx, s->gezeigt)) s->meldung = M_GING_NICHT;
    } else if (code == NSH_T_STANDARD) {
        if (s->gezeigt && a->standard && !a->standard(a->ctx, s->gezeigt)) s->meldung = M_GING_NICHT;
    } else if (code == NSH_T_LOESCHEN) {
        if (u->seite != NSH_S_REZEPT || !s->gezeigt || !a->loeschen) return 0;
        if (!frage || u->jetzt_ms - frage < DOPPELT_MS) s->frage_ms = u->jetzt_ms;
        else if (a->loeschen(a->ctx, s->gezeigt)) s->rezept = 0, s->blatt = 0, seite = NSH_S_LISTE;
        else s->meldung = M_GING_NICHT;
    } else if (code == NSH_T_SPEICHERN) {
        if (!s->shot || !a->speichern) return 0;
        const int st = a->speichern(a->ctx, s->shot);
        if (st != 200 && st != 201) s->meldung = st == 409 ? M_VOLL : M_GING_NICHT;
    } else if (code >= NSH_T_STERN && code < NSH_T_STERN + 5) {
        if (s->shot && a->bewerten && !a->bewerten(a->ctx, s->shot, code - NSH_T_STERN + 1)) s->meldung = M_GING_NICHT;
    } else {
        neu = false;
    }
    if (neu) s->gueltig = false;
    return seite;
}
