// Host-Test der Fehlerhilfe (n_fehler_hilfe.c): vollständig, Längen, keine leeren Felder, Namen wie rr_fehler_text, Gründe wie
// hal_konst.h, Livewerte wie die API-Datei, und kein Handgriff am Gerät ohne gezogenen Netzstecker davor.
//   fehler_hilfe_test <hal_konst.h> <api-platine.json>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "n_fehler_hilfe.h"
#include "rr_protokoll.h"

static int fehler, pruefungen;
static const char *g_wo = "";
#define PRUEFE(x)                                                                     \
    do {                                                                              \
        pruefungen++;                                                                 \
        if (!(x)) {                                                                   \
            fehler++;                                                                 \
            printf("FEHLER %s:%d [%s]: %s\n", __FILE__, __LINE__, g_wo, #x);          \
        }                                                                             \
    } while (0)

static char *lesen(const char *pfad)
{
    FILE *f = fopen(pfad, "rb");
    if (!f) return NULL;
    char *p = calloc(1, 1 << 20);
    size_t n = p ? fread(p, 1, (1 << 20) - 1, f) : 0;
    fclose(f);
    if (n) return p;
    free(p);
    return NULL;
}

static int zeichen(const char *s)   // UTF-8: Folgebytes zählen nicht
{
    int n = 0;
    for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

static bool hat(const char *s, const char *teil) { return strstr(s, teil) != NULL; }

static void satz(const char *s, int max)
{
    PRUEFE(s != NULL);
    if (!s) return;
    PRUEFE(s[0] && s[0] != ' ');
    PRUEFE(zeichen(s) <= max);
    if (zeichen(s) > max) printf("  %d > %d: %s\n", zeichen(s), max, s);
    PRUEFE(s[0] && s[strlen(s) - 1] != ' ');
    PRUEFE(!hat(s, "  ") && !hat(s, "TODO"));
}

static int liste(const char *const *l, int max)
{
    int n = 0;
    while (n <= NFH_LISTE && l[n]) satz(l[n++], max);
    PRUEFE(n <= NFH_LISTE);
    return n;
}

// Wörter, die einen Handgriff in der Maschine bedeuten
static bool am_geraet(const char *s)
{
    static const char *const wort[] = {"CN1", "CN2", "CN3", "CN4", "CN5", "CN7", "CN8", "CNP", "Z3", "Kabel", "Ader", "Klemme",
                                       "piept", "messen", "kΩ", "Deckel"};
    for (size_t i = 0; i < sizeof wort / sizeof *wort; i++)
        if (hat(s, wort[i])) return true;
    return false;
}

static void pruefschritte(const n_fehler_hilfe_t *h)
{
    bool gezogen = false;
    for (int i = 0; h->pruefen[i]; i++) {
        const char *s = h->pruefen[i];
        if (!strncmp(s, "Netzstecker ziehen", 18) || !strncmp(s, "Sofort den Netzstecker ziehen", 29)) gezogen = true;
        if (hat(s, "einstecken")) gezogen = false;
        if (am_geraet(s) && !gezogen) printf("  ohne gezogenen Netzstecker: %s\n", s);
        PRUEFE(!am_geraet(s) || gezogen);
        PRUEFE(!hat(s, "unter Spannung") && !hat(s, "Volt"));
        if (hat(s, "kΩ")) PRUEFE(hat(s, "abziehen") && (hat(s, "CN1") || hat(s, "CN2")));   // nur dort gibt es Messwerte
    }
}

static const cJSON *wert(const cJSON *api, const char *pfad)
{
    const cJSON *o = cJSON_GetObjectItem(cJSON_GetObjectItem(api, "GET platine/diagnose"), "antwort");
    if (!strncmp(pfad, "software.", 9)) {
        o = cJSON_GetObjectItem(cJSON_GetObjectItem(api, "GET platine/software"), "antwort");
        pfad += 9;
    }
    char teil[32];
    while (o && *pfad) {
        size_t n = strcspn(pfad, ".");
        if (n >= sizeof teil) return NULL;
        memcpy(teil, pfad, n);
        teil[n] = 0;
        pfad += n + (pfad[n] == '.');
        if (cJSON_IsArray(o)) {        // fuehler: Eintrag nach seinem Namen
            const cJSON *e, *treffer = NULL;
            cJSON_ArrayForEach(e, o)
            {
                const char *name = cJSON_GetStringValue(cJSON_GetObjectItem(e, "name"));
                if (name && !strcmp(name, teil)) treffer = e;
            }
            o = treffer;
        } else {
            o = cJSON_GetObjectItemCaseSensitive(o, teil);
        }
    }
    return o;
}

static void klebt_text(const n_fehler_hilfe_t *h)
{
    // F10/F11 lassen sich erst nach Netz-Aus/Ein quittieren (or_waechter.c)
    if (h->gruppe == NFH_KERN && (h->nr == RR_F_SSR_KLEBT_KAFFEE || h->nr == RR_F_SSR_KLEBT_DAMPF)) PRUEFE(h->folge && strstr(h->folge, "wieder eingesteckt"));
}

static void eintrag(const n_fehler_hilfe_t *h, const cJSON *api)
{
    klebt_text(h);
    static char wo[96];
    snprintf(wo, sizeof wo, "Gruppe %d Nr %d", h->gruppe, h->nr);
    g_wo = wo;
    satz(h->name, h->moeglich ? 32 : 48);
    satz(h->bedeutung, 170);
    satz(h->folge, 170);
    satz(h->moeglich_grund, 170);
    PRUEFE(liste(h->ursachen, 100) >= 1);
    PRUEFE(liste(h->pruefen, 130) >= 1);
    pruefschritte(h);
    for (int i = 0; i < 2; i++) satz(h->titel[i], NFH_TITEL_ZEICHEN);
    satz(h->handlung[0], NFH_HANDLUNG_ZEICHEN);
    PRUEFE(h->handlung[1] || !h->handlung[2]);     // keine Lücke zwischen den Zeilen
    for (int i = 0; i < 3; i++) {
        if (!h->handlung[i]) continue;
        satz(h->handlung[i], NFH_HANDLUNG_ZEICHEN);
        // Die Seite erscheint auch ohne ESP. Nur die Einrichtung (F21, nach F22 wieder nötig) geht allein über die App
        bool app = h->gruppe == NFH_KERN && (h->nr == RR_F_KEINE_KENNLINIE || h->nr == RR_F_EINSTELLUNGEN);
        PRUEFE((app || !hat(h->handlung[i], "App")) && !hat(h->handlung[i], "WLAN") && !hat(h->handlung[i], "Diagnose"));
    }
    int n = 0;
    for (; n <= NFH_LISTE && h->werte[n]; n++) {
        if (!wert(api, h->werte[n])) printf("  nicht in der API-Datei: %s\n", h->werte[n]);
        PRUEFE(wert(api, h->werte[n]) != NULL);
    }
    PRUEFE(n <= NFH_LISTE);
    // Zum Speicher des ESP gibt es in der Diagnose keinen Wert
    PRUEFE(n > 0 || !h->moeglich || (h->gruppe == NFH_ESP && h->nr == NFH_E_SPEICHER));
}

// Jedes „#define HAL_G_NAME n“ braucht einen Eintrag mit derselben Zahl unter demselben Namen
static void gruende(const char *text)
{
    static const struct { const char *name; int nr; } bekannt[] = {
#define G(x) {#x, NFH_G_##x}
        G(NEUSTART), G(EINTRITT), G(VEKTOR), G(TAKT), G(ABGLEICH), G(PRUEFSUMME), G(CRC), G(STAPEL), G(ZEIT), G(ABLAUF), G(AUSGANG),
        G(NVM), G(ENDE), G(EINSPRUNG), G(LADER), G(UEBERGABE),
#undef G
    };
    int gefunden = 0;
    for (const char *p = text; (p = strstr(p, "#define HAL_G_")) != NULL; p++) {
        char name[32] = "";
        int nr = -1;
        PRUEFE(sscanf(p, "#define HAL_G_%31s %d", name, &nr) == 2);
        g_wo = name;
        bool treffer = false;
        for (size_t i = 0; i < sizeof bekannt / sizeof *bekannt; i++)
            if (!strcmp(bekannt[i].name, name) && bekannt[i].nr == nr) treffer = true;
        PRUEFE(treffer);
        PRUEFE(n_fehler_hilfe_grund(nr) != NULL);
        gefunden++;
        g_wo = "Gründe";
    }
    // Der 16. (UEBERGABE) kommt mit Paket M2 in hal_konst.h
    PRUEFE(gefunden >= 15);
}

int main(int argc, char **argv)
{
    char *konst = argc > 1 ? lesen(argv[1]) : NULL, *json = argc > 2 ? lesen(argv[2]) : NULL;
    cJSON *api = json ? cJSON_Parse(json) : NULL;
    if (!konst || !api) {
        printf("FEHLER: hal_konst.h oder API-Datei nicht lesbar\n");
        return 1;
    }
    size_t n = 0;
    const n_fehler_hilfe_t *alle = n_fehler_hilfe_alle(&n);
    PRUEFE(alle && n == 27 + 18 + 7);              // F01 bis F27, Gründe 0 bis 16 und Unterspannung, 101 bis 107
    for (size_t i = 0; alle && i < n; i++) {
        eintrag(&alle[i], api);
        for (size_t k = 0; k < i; k++) PRUEFE(alle[k].gruppe != alle[i].gruppe || alle[k].nr != alle[i].nr);
    }

    for (int nr = 1; nr < RR_F_ANZAHL; nr++) {
        const n_fehler_hilfe_t *h = n_fehler_hilfe(nr);
        g_wo = rr_fehler_text(nr);
        PRUEFE(h && h->gruppe == NFH_KERN && h->nr == nr);
        if (h) PRUEFE(!strcmp(h->name, rr_fehler_text(nr)));
    }
    // Welche der Kern der Originalplatine meldet: or_waechter.c und or_kern.c (Aufrufe von or_fehler und or_ursachen)
    static const uint8_t gibt_es[] = {1, 2, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 19, 20, 21, 22, 25};
    for (int nr = 1; nr < RR_F_ANZAHL; nr++) {
        const n_fehler_hilfe_t *h = n_fehler_hilfe(nr);
        bool da = memchr(gibt_es, nr, sizeof gibt_es) != NULL;
        g_wo = rr_fehler_text(nr);
        if (h) PRUEFE(h->moeglich == da);
        // F19, F21 und F25 verriegeln nicht (nur or_ursachen, kein or_fehler)
        if (h) PRUEFE(h->quittierbar == (da && nr != 19 && nr != 21 && nr != 25));
    }

    gruende(konst);
    for (int e = NFH_E_KEINE_VERBINDUNG; e < NFH_E_ENDE; e++) {
        g_wo = "ESP";
        PRUEFE(n_fehler_hilfe(e) && n_fehler_hilfe(e)->gruppe == NFH_ESP && !n_fehler_hilfe(e)->quittierbar);
    }
    g_wo = "Zugriff";
    PRUEFE(!n_fehler_hilfe(0) && !n_fehler_hilfe(28) && !n_fehler_hilfe(100) && !n_fehler_hilfe(108) && !n_fehler_hilfe(-1) &&
           !n_fehler_hilfe(257));
    PRUEFE(!n_fehler_hilfe_grund(17) && !n_fehler_hilfe_grund(-1) && !n_fehler_hilfe_grund(256));
    PRUEFE(n_fehler_hilfe_grund(NFH_G_TAKT) && n_fehler_hilfe_neustart(3, NFH_G_TAKT) == n_fehler_hilfe_grund(NFH_G_TAKT));
    PRUEFE(n_fehler_hilfe_neustart(3, 77) == n_fehler_hilfe_grund(NFH_G_OHNE));
    PRUEFE(n_fehler_hilfe_neustart(5, NFH_G_TAKT) == n_fehler_hilfe_grund(NFH_G_UNTERSPANNUNG));   // alter Merker zählt nicht
    PRUEFE(!n_fehler_hilfe_neustart(1, 0) && !n_fehler_hilfe_neustart(2, 0) && !n_fehler_hilfe_neustart(4, 1));

    cJSON_Delete(api);
    free(json);
    free(konst);
    printf("fehler_hilfe: %d Prüfungen, %d Fehler\n", pruefungen, fehler);
    return fehler ? 1 : 0;
}
