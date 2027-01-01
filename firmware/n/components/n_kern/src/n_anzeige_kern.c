// Seiten des ESP am Display der Originalplatine: Anbindung an Kern und Leitung. Beschreibung in n_anzeige.h.
#include "n_anzeige_intern.h"
#include "n_muehle.h"
#include "n_waage.h"
#include "n_waage_kern.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "n_regel.h"
#include "n_sprache.h"
#include "n_uhr.h"
#include <math.h>

// ================================================================== Zeitplan ↔ Kalender (Regeln in n_anzeige_intern.h)
static const char *const ZEIT_VORGABE[2][2] = {{"08:00", "10:00"}, {"14:00", "16:00"}};   // Vorgabe ab Werk

static bool am_display(const np_plan_t *p) { return p->aus[0] && strcmp(p->modus, "aus") != 0; }

static int kennung(const np_plan_t *p) { return strncmp(p->id, "u1-", 3) == 0 ? 1 : strncmp(p->id, "u2-", 3) == 0 ? 2 : 0; }

// Welche Pläne sind Uhrzeit 1 und 2 des Tages d (0–6)? -1 = keiner
static void tagesplaene(const np_plan_t *plan, int n, int d, int out[2])
{
    int a[2] = {-1, -1}, z = 0;
    for (int aktiv = 1; aktiv >= 0; aktiv--)
        for (int i = 0; i < n && z < 2; i++)
            if (plan[i].tage & (2 << d) && am_display(&plan[i]) && plan[i].aktiv == aktiv) a[z++] = i;
    if (z == 1) {
        const int platz = kennung(&plan[a[0]]) == 2;
        out[platz] = a[0];
        out[1 - platz] = -1;
        return;
    }
    if (z == 2) {
        if (a[0] > a[1]) {
            const int t = a[0];
            a[0] = a[1];
            a[1] = t;
        }
        const int k0 = kennung(&plan[a[0]]), k1 = kennung(&plan[a[1]]);
        if ((k0 == 2 && k1 != 2) || (k1 == 1 && k0 != 1)) {
            const int t = a[0];
            a[0] = a[1];
            a[1] = t;
        }
    }
    out[0] = a[0];
    out[1] = a[1];
}

static void uhr_lesen(const char *s, uint8_t *t)   // „HH:MM“, geprüft in np_plaene_pruefen
{
    t[0] = (uint8_t)((s[0] - '0') * 10 + s[1] - '0');
    t[1] = (uint8_t)((s[3] - '0') * 10 + s[4] - '0');
}
static void uhr_schreiben(const uint8_t *t, char *s, size_t max) { snprintf(s, max, "%02u:%02u", t[0] % 24u, t[1] % 60u); }

static void zeit_aus_plan(const np_plan_t *p, int platz, nanz_zeit_t *z)
{
    memset(z, 0, sizeof *z);
    uhr_lesen(p ? p->zeit : ZEIT_VORGABE[platz][0], &z->t[0]);
    uhr_lesen(p ? p->aus : ZEIT_VORGABE[platz][1], &z->t[2]);
    if (!p) return;
    z->an = p->aktiv;
    z->abgesenkt = strcmp(p->modus, "abgesenkt") == 0;
    z->bereit_um = p->bereit_um;
    n_kopieren(z->plan, sizeof z->plan, p->id);
}

void nanz_woche_aus_plaenen(const np_plan_t *plan, int n, nanz_woche_t *w)
{
    for (int d = 0; d < 7; d++) {
        int p[2];
        tagesplaene(plan, n, d, p);
        for (int s = 0; s < 2; s++) zeit_aus_plan(p[s] >= 0 ? &plan[p[s]] : NULL, s, &w->z[d][s]);
    }
}

typedef struct {
    np_plan_t plan[NP_MAX];
    int n;
    int platz[7][2];                   // Plan hinter jeder Uhrzeit, -1 = keiner
    int quelle[7][2];                  // Plan, aus dem eine geänderte Uhrzeit kommt, -1 = keiner
} arbeit_t;

static void verschieben(arbeit_t *a, int ab, int um)
{
    for (int i = 0; i < 14; i++) {
        if (a->platz[i / 2][i % 2] >= ab) a->platz[i / 2][i % 2] += um;
        if (a->quelle[i / 2][i % 2] >= ab) a->quelle[i / 2][i % 2] += um;
    }
}

static void entfernen(arbeit_t *a, int i)
{
    for (int x = 0; x < 14; x++)
        if (a->quelle[x / 2][x % 2] == i) a->quelle[x / 2][x % 2] = -1;
    memmove(&a->plan[i], &a->plan[i + 1], sizeof(np_plan_t) * (size_t)(a->n - i - 1));
    a->n--;
    verschieben(a, i + 1, -1);
}

static void werte_setzen(np_plan_t *p, const nanz_zeit_t *z)
{
    uhr_schreiben(&z->t[0], p->zeit, sizeof p->zeit);
    uhr_schreiben(&z->t[2], p->aus, sizeof p->aus);
    n_kopieren(p->modus, sizeof p->modus, z->abgesenkt ? "abgesenkt" : "bereit");
    p->bereit_um = z->bereit_um;
    p->aktiv = z->an;
}

// Nimmt der Plan i den Tag d als Uhrzeit s auf, ohne dass die andere Uhrzeit verrutscht?
static bool passt(arbeit_t *a, int i, int d, int s)
{
    int p[2];
    a->plan[i].tage |= (uint8_t)(2 << d);
    tagesplaene(a->plan, a->n, d, p);
    if (p[s] == i && p[1 - s] == a->platz[d][1 - s]) {
        a->platz[d][s] = i;
        return true;
    }
    a->plan[i].tage &= (uint8_t)~(2 << d);
    return false;
}

// Uhrzeit s am Tag d anlegen. alt = Pläne vor dem Speichern, für den Namen
static bool anlegen(arbeit_t *a, int d, int s, const nanz_zeit_t *z, const np_plan_t *alt, int alt_n)
{
    nanz_zeit_t v;
    for (int i = 0; i < a->n; i++) {        // ein gleicher Plan ist schon da
        const np_plan_t *p = &a->plan[i];
        if (!p->tage || p->tage & (2 << d) || !am_display(p)) continue;
        zeit_aus_plan(p, s, &v);
        if (nanz_zeit_gleich(&v, z) && passt(a, i, d, s)) return true;
    }
    const int q = a->quelle[d][s];
    if (q >= 0 && a->plan[q].tage == 0) {   // der eigene Plan gehörte nur zu diesem Tag: an Ort und Stelle
        werte_setzen(&a->plan[q], z);
        if (passt(a, q, d, s)) return true;
    }
    for (int i = 0; a->n == NP_MAX && i < a->n; i++)
        if (a->plan[i].tage == 0) entfernen(a, i);
    if (a->n == NP_MAX) return false;
    const int o = a->platz[d][1 - s], hier = s == 0 && o >= 0 ? o : a->n;
    memmove(&a->plan[hier + 1], &a->plan[hier], sizeof(np_plan_t) * (size_t)(a->n - hier));
    a->n++;
    verschieben(a, hier, 1);
    np_plan_t *p = &a->plan[hier];
    memset(p, 0, sizeof *p);
    for (int nr = 1, belegt = 1; belegt; nr++) {
        char id[sizeof p->id];
        snprintf(id, sizeof id, "u%d-%d", s + 1, nr);
        belegt = 0;
        for (int i = 0; i < a->n; i++) belegt |= strcmp(a->plan[i].id, id) == 0;
        if (!belegt) n_kopieren(p->id, sizeof p->id, id);
    }
    snprintf(p->name, sizeof p->name, "Uhrzeit %d", s + 1);
    for (int i = 0; i < alt_n; i++)
        if (z->plan[0] && strcmp(alt[i].id, z->plan) == 0) n_kopieren(p->name, sizeof p->name, alt[i].name);
    werte_setzen(p, z);
    p->tage = (uint8_t)(2 << d);
    a->platz[d][s] = hier;
    return true;
}

static bool aendern(arbeit_t *a, const np_plan_t *alt, int alt_n, const nanz_woche_t *w)
{
    nanz_woche_t ist;
    bool neu[7][2];
    nanz_woche_aus_plaenen(alt, alt_n, &ist);
    // Erst alle geänderten Uhrzeiten aus ihren Plänen nehmen: Was dabei frei wird, lässt sich wiederverwenden
    for (int d = 0; d < 7; d++) {
        tagesplaene(alt, alt_n, d, a->platz[d]);
        for (int s = 0; s < 2; s++) {
            neu[d][s] = !nanz_zeit_gleich(&ist.z[d][s], &w->z[d][s]);
            a->quelle[d][s] = neu[d][s] ? a->platz[d][s] : -1;
            if (!neu[d][s]) continue;
            if (a->platz[d][s] >= 0) a->plan[a->platz[d][s]].tage &= (uint8_t)~(2 << d);
            a->platz[d][s] = -1;
        }
    }
    for (int d = 0; d < 7; d++) {
        if (!neu[d][0] && !neu[d][1]) continue;
        for (int s = 0; s < 2; s++) {
            const nanz_zeit_t *z = &w->z[d][s];
            nanz_zeit_t leer;
            zeit_aus_plan(NULL, s, &leer);
            if (!neu[d][s] || nanz_zeit_gleich(z, &leer)) continue;   // aus mit Rockets Vorgabe: kein Plan nötig
            if (!anlegen(a, d, s, z, alt, alt_n) && z->an) return false;   // Ausschalten geht auch bei voller Liste
        }
        // Ohne Uhrzeit 1 rückte ein Plan ohne Kennung vor: Dann hält ein ausgeschalteter den Platz frei
        int p[2];
        tagesplaene(a->plan, a->n, d, p);
        if (a->platz[d][0] < 0 && a->platz[d][1] >= 0 && p[0] == a->platz[d][1]) (void)anlegen(a, d, 0, &w->z[d][0], alt, alt_n);
    }
    for (int i = a->n - 1; i >= 0; i--)
        if (a->plan[i].tage == 0) entfernen(a, i);
    return true;
}

bool nanz_plaene_aus_woche(np_plan_t *plan, uint8_t *n, const nanz_woche_t *w)
{
    arbeit_t *a = calloc(1, sizeof *a);     // 4 KB, zu viel für den Stapel der Leitung
    if (!a) return false;
    memcpy(a->plan, plan, sizeof(np_plan_t) * *n);
    a->n = *n;
    const bool ok = aendern(a, plan, *n, w);
    if (ok) {
        memcpy(plan, a->plan, sizeof(np_plan_t) * (size_t)a->n);
        *n = (uint8_t)a->n;
    }
    free(a);
    return ok;
}

// ================================================================== Anbindung
#define INFO_MS 1000                   // Systemdaten (WLAN, Hotspot, Uhrzeit) so oft holen

#define WAAGE_WEG_MS 8000   // eine kurze Lücke im WLAN ändert die Taste nicht
#define WAAGE_WUNSCH_MS 6000   // so lange zeigt die Taste das Getippte: Die Waage braucht nach dem Einschalten 1 bis 3 s bis zum ersten Wert
#define VORBR_N 3                       // Vorbrühen an, Pumpe an, Pause (RR_E_VORBRUEHEN_*)
#define VORBR_SCHRITT_MS 500
struct nanz_kern {
    nanz_t n;
    n_kern_t *k;
    n_regel_t *r;
    int64_t info_ms, licht_ms, jetzt_ms;
    bool wlan, hotspot;
    uint8_t ip[4], balken;
    uint16_t kennung;
    char fw[16];
    uint32_t ereignisse;               // so weit gelesen
    uint8_t fehler;                    // zuletzt aufgetreten, seit dem Start des ESP
    int64_t fehler_ms;                 // Laufzeit
    bool update;
    void *muehle_ctx;
    uint8_t (*muehle_stand)(void *ctx);
    void (*muehle_schalten)(void *ctx);
    void *waage_ctx;
    void (*waage_schalten)(void *ctx, bool an);
    void *zwei_ctx;
    void (*zwei_stand)(void *ctx, nwz_stand_t *s);
    uint8_t (*zwei_wunsch)(void *ctx, uint8_t was);
    void (*zwei_siebe)(void *ctx, nbr_siebe_t *l);
    void (*zwei_merken)(void *ctx, int32_t leer_cg);
    nbr_t br;                          // geführter Kaffee nach Brew Ratio
    nbr_siebe_t siebe;
    int64_t br_ms, br_eben_ms, br_da_ms;   // zuletzt gerechnet, zuletzt um das Gewicht gebeten, Maschine zuletzt gehört
    int64_t zwei_ms;                   // „Dosis“ steht: zuletzt um das Gewicht gebeten
    uint8_t waage, waage_wunsch;       // zuletzt sicher bekannt bzw. getippt: 1 aus, 2 an, 0 = nichts
    int64_t waage_ms, waage_wunsch_ms;
    // Vorbrühen: Gewünschtes steht sofort in der Lage, geschrieben wird je Wert ein Auftrag nach dem anderen
    struct {
        bool offen;                    // die Hauptplatine hat ziel noch nicht bestätigt
        int32_t ziel, gesendet;
        uint32_t job;                  // 0 = keiner unterwegs
        uint8_t falsch;                // Antworten in Folge mit einem anderen Wert als dem gesendeten
    } vorbr[VORBR_N];
    // Seite „Rezept“: Tipps stehen sofort in der Lage, geschrieben wird gesammelt, wenn eine Weile keiner mehr kommt
    struct {
        uint8_t geaendert;             // je nsh_wert_t ein Bit, darüber „zu lang ab“
        uint16_t dosis, ausbeute;      // Verhältnis, von dem die Tipps ausgehen (Brew Ratio)
        uint32_t id;                   // Rezept, dem die Änderung gehört, 0 = allgemein
        int64_t ms;                    // letzter Tipp
        double warn;                   // shot.warn_ab_s, rückt mit „bis“ nach
        nsh_stellen_t x;
    } st;
    struct { uint32_t id, stand, crc; } neu;   // zuletzt mit „Neues Rezept“ angelegt, noch unberührt, solange stand gilt
    struct { bool da; uint32_t id, stand; nsh_rezept_t r; } rz;   // Name und Vorbrühen liegen im Flash
};

static bool eigene_software(const nanz_kern_t *a)
{
    return n_regel_geraet(a->r) == RR_G_ORIGINALPLATINE && n_regel_verbunden(a->r) && a->r->hallo_da && a->r->status_da;
}

static bool cb_senden(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n) { return n_regel_roh(((nanz_kern_t *)ctx)->r, typ, nutz, n); }

static void info_holen(nanz_kern_t *a)
{
    n_system_info_t si;
    memset(&si, 0, sizeof si);
    si.heap_frei = si.psram_frei = si.heap_min = si.start_stapel_frei = -1;
    si.ntp_letzte_ms = N_KEINE;
    if (a->k->pf.system_info) a->k->pf.system_info(a->k->pf.ctx, &si);
    unsigned b[4];
    a->wlan = si.wlan_ssid && si.wlan_ip && sscanf(si.wlan_ip, "%3u.%3u.%3u.%3u", &b[0], &b[1], &b[2], &b[3]) == 4;
    for (int i = 0; i < 4 && a->wlan; i++) a->ip[i] = (uint8_t)b[i];
    // Grenzen wie im Webinterface (web/seiten/wlan.js: −60 und −72 dBm), die vierte Stufe im selben Abstand
    a->balken = si.wlan_rssi >= -60 ? 4 : si.wlan_rssi >= -72 ? 3 : si.wlan_rssi >= -84 ? 2 : 1;
    a->hotspot = si.hotspot;
    a->kennung = si.hotspot_kennung;
    const char *fw = si.fw ? si.fw : FW_N;
    n_kopieren(a->fw, sizeof a->fw, strncmp(fw, "n-", 2) == 0 ? fw + 2 : fw);
}

static void cb_wlan_oeffnen(void *ctx) { n_kern_wlan_oeffnen(((nanz_kern_t *)ctx)->k); }

// Derselbe Weg wie „Kopplung starten“ in der App
static bool cb_kopplung_starten(void *ctx)
{
    static const char koerper[] = "{\"aktion\":\"kopplung_starten\"}";
    n_json_t j;
    nj_init(&j, 4096);
    const int status = n_kern_api(((nanz_kern_t *)ctx)->k, "POST", "/api/v1/matter", NULL, koerper, sizeof koerper - 1, "display", &j);
    nj_frei(&j);
    return status == 200;
}

// Regeln der Seiten 31–34 und 51, in der Reihenfolge von nanz_regel_t. Schalter [an, aus], led.standby [aus, an, blinkt]
static const char *const REGEL_ID[NANZ_R_ANZAHL] = {
    "anzeige.nacht_von", "anzeige.nacht_bis", "anzeige.helligkeit_tag", "anzeige.helligkeit_nacht", "anzeige.helligkeit_standby",
    "mini.an", "mini.timer", "mini.heizen", "mini.pumpe", "mini.bereit", "mini.halten_s", "mini.helligkeit_tag", "mini.helligkeit_nacht",
    "led.an", "led.standby", "led.aufheizen", "led.fehler", "anzeige.temperatur", "anzeige.shots_taste", "shot.empfehlung"};
static const char *const LED_STANDBY[] = {"aus", "an", "blinkt"};

typedef enum { RA_UHR, RA_ZAHL, RA_SCHALTER, RA_WAHL, RA_EINHEIT } regel_art_t;
static regel_art_t regel_art(nanz_regel_t r)
{
    if (r <= NANZ_R_NACHT_BIS) return RA_UHR;
    if (r == NANZ_R_LED_STANDBY) return RA_WAHL;
    if (r == NANZ_R_TEMPERATUR) return RA_EINHEIT;
    return (r >= NANZ_R_MINI_AN && r <= NANZ_R_MINI_BEREIT) || r >= NANZ_R_LED_AN ? RA_SCHALTER : RA_ZAHL;
}

static uint16_t regel_lesen(const n_kern_t *k, nanz_regel_t r)
{
    const char *t = nk_regel_text(k, REGEL_ID[r], "");
    switch (regel_art(r)) {
    case RA_UHR: {
        uint8_t u[2] = {0, 0};
        if (strlen(t) == 5) uhr_lesen(t, u);
        return (uint16_t)((u[0] % 24) * 60 + u[1] % 60);
    }
    case RA_SCHALTER: return strcmp(t, "an") == 0;
    case RA_WAHL: return strcmp(t, "blinkt") == 0 ? 3 : strcmp(t, "an") == 0 ? 2 : 1;
    case RA_EINHEIT: return strcmp(t, "F") == 0 ? 2 : 1;
    default: {
        const double v = nk_regel_zahl(k, REGEL_ID[r], 0);
        return v > 0 && v <= 100 ? (uint16_t)(v + 0.5) : 0;
    }
    }
}

static uint8_t licht_stufe(const n_kern_t *k, nanz_regel_t r)   // Prozent → 1 … 63
{
    const int v = (regel_lesen(k, r) * RR_LICHT_VOLL + 50) / 100;
    return (uint8_t)(v < 1 ? 1 : v);
}

static bool regel_an(const n_kern_t *k, nanz_regel_t r) { return regel_lesen(k, r) == 1; }

// 0 sperrt die Status-LED, die Regeln led.* werden trotzdem gespeichert. Frei: Mit Rockets Software leuchtete sie
// dauernd, die Pumpe kann also nicht an diesem Ausgang hängen (docs/originalplatine/pins.md)
#ifndef N_LED_FREI
#define N_LED_FREI 1
#endif

// Status-LED nach Lage. Ein Fehler geht vor dem Standby
static uint8_t led_von(const nanz_kern_t *a)
{
    const n_kern_t *k = a->k;
    const rr_status_t *s = &a->r->status;
    if (!N_LED_FREI || !regel_an(k, NANZ_R_LED_AN)) return RR_LED_AUS;
    if ((s->fehler_verriegelt || s->zustand == RR_Z_FEHLER) && regel_an(k, NANZ_R_LED_FEHLER)) return RR_LED_SCHNELL;
    if (s->zustand == RR_Z_STANDBY) {
        static const uint8_t JE_WAHL[] = {RR_LED_AUS, RR_LED_AN, RR_LED_RUHIG};
        return JE_WAHL[regel_lesen(k, NANZ_R_LED_STANDBY) - 1];
    }
    // Durchwärmen zählt zum Aufheizen, wie die Bohne am kleinen Display (n_mini.c)
    const bool heizt = !nk_kuehlt(k) && (s->zustand == RR_Z_AUFHEIZEN || s->zustand == RR_Z_FUELLEN ||
                                         (s->zustand == RR_Z_BEREIT && !nk_durchgewaermt(k)));
    return heizt && regel_an(k, NANZ_R_LED_AUFHEIZEN) ? RR_LED_BLINKT : RR_LED_AN;
}

static bool fahrenheit(const n_kern_t *k) { return !strcmp(nk_regel_text(k, "anzeige.temperatur", "C"), "F"); }

static int32_t licht_arg(const nanz_kern_t *a)
{
    const n_kern_t *k = a->k;
    const bool nacht = nk_nacht(k, k->ms > UHR_GESTELLT);
    return licht_stufe(k, nacht ? NANZ_R_HELL_NACHT : NANZ_R_HELL_TAG) | licht_stufe(k, NANZ_R_HELL_STANDBY) << 8 |
           (int32_t)led_von(a) << 16 | (int32_t)(fahrenheit(k) ? RR_EINHEIT_F : RR_EINHEIT_C) << 24;
}

// Abdunkeln der Hauptseite auf die Helligkeit im Standby (bis 0.4.28 die der Nacht: 40 % fielen am Glas nicht auf). Gezählt wird auf der Hauptplatine, sie sieht jede Bedienung. Was der ESP Schritt für
// Schritt führt, kennt sie nicht: solange aus
static int32_t schoner_arg(const nanz_kern_t *a)
{
    const n_kern_t *k = a->k;
    const int32_t s = (int32_t)(nk_regel_zahl(k, "anzeige.schoner_min", 0) * 60);
    if (s < RR_SCHONER_MIN || s > RR_SCHONER_MAX || a->br.stand || k->l.reinigung_an) return RR_SCHONER_AUS;
    return s | (int32_t)licht_stufe(k, NANZ_R_HELL_STANDBY) << 16;
}

// ------------------------------------------------------------------ Wartung (Seiten 35 und 36)
// Reihenfolge der Zeilen auf Seite 35, Arten wie protokoll.yaml › wartung
static const char *const WARTUNG_ART[NANZ_WARTUNGEN] = {"rueckspuelen", "filter", "entkalken"};

static void wartung_lage(const n_kern_t *k, nanz_lage_t *l)
{
    for (int z = 0; z < NANZ_WARTUNGEN; z++) {
        l->wartung[z].seit = -1;
        for (int i = 0; k->w_gerechnet && i < k->v.n_wartung; i++) {
            const nau_wartung_t *s = &k->w[i];
            if (strcmp(k->v.wartung[i].art, WARTUNG_ART[z])) continue;
            // Filter und Entkalken zeigt die Seite in vollen Monaten, das Intervall ist schon in Monaten
            const int64_t seit = s->seit == N_KEINE || k->v.wartung[i].bezuege ? s->seit : nau_monate_voll(s->ms, k->ms);
            l->wartung[z].seit = seit == N_KEINE ? -1 : seit > 99999 ? 99999 : (int32_t)seit;
            l->wartung[z].faellig = s->faellig == 1;
            if (s->intervall > 0) l->wartung[z].intervall = s->intervall;
        }
    }
}

static const uint16_t VORBR[VORBR_N] = {RR_E_VORBRUEHEN_AN, RR_E_VORBRUEHEN_MS, RR_E_VORBRUEHEN_PAUSE};

// Taste der Waage: an und aus gelten sofort. Kommt gerade kein Gewicht oder ist sie weg, bleibt eine Weile, was zuletzt galt
static uint8_t waage_taste(nanz_kern_t *a)
{
    const nwk_stand_t s = nwk_stand(a->k);
    const int64_t ms = a->jetzt_ms;
    if (s == NWK_S_KEINE) return a->waage = a->waage_wunsch = 0;
    if (s == NWK_S_AN || s == NWK_S_AUS) a->waage = (uint8_t)s, a->waage_ms = ms;
    if (a->waage_wunsch && (a->waage_wunsch == (uint8_t)s || ms - a->waage_wunsch_ms >= WAAGE_WUNSCH_MS)) a->waage_wunsch = 0;
    if (a->waage_wunsch) return a->waage_wunsch;
    if (a->waage && ms - a->waage_ms < WAAGE_WEG_MS) return a->waage;
    return s == NWK_S_GETRENNT ? 3 : 1;
}

static void shots_lage(const n_kern_t *k, nsh_lage_t *l);
static void waage_lage(const nanz_kern_t *a, const nanz_lage_t *n, nsh_waage_t *l);
static void dosis_lage(const nanz_kern_t *a, nsh_dosis_t *d);
static void brauen_lage(const nanz_kern_t *a, const nanz_lage_t *n, nsh_brauen_t *x);
static void stellen_lage(nanz_kern_t *a, nsh_stellen_t *x);
static void cb_lage(void *ctx, nanz_lage_t *l)
{
    nanz_kern_t *a = ctx;
    const rr_status_t *s = &a->r->status;
    l->verbunden = eigene_software(a);
    l->display = l->verbunden && s->flags & RR_FL_ANZEIGE;
    l->kalender = a->k->plaene_aktiv;
    l->wlan = a->wlan;
    memcpy(l->ip, a->ip, sizeof l->ip);
    l->balken = a->balken;
    l->hotspot = a->hotspot;
    l->kennung = a->kennung;
    l->fw_platine = a->r->hallo_da ? a->r->hallo.fw_version : 0;
    n_kopieren(l->fw_esp, sizeof l->fw_esp, a->fw);
    l->update = a->update;
    l->muehle = a->muehle_stand ? a->muehle_stand(a->muehle_ctx) : 0;
    l->waage = waage_taste(a);
    nmu_regeln_t mr;
    nmu_kern_regeln(a->k, &mr);
    l->muehle_einschalten = (uint8_t)(mr.einschalten + 1);
    l->muehle_min = mr.durchwaermen_min;
    const char *zustand = a->k->l.zustand, *phase = a->k->l.phase;
    if (zustand && (!strcmp(zustand, "standby") || !strcmp(zustand, "eco") || !strcmp(zustand, "fehler") || !strcmp(zustand, "aus"))) {
        l->durch = 1;
    } else if (zustand && phase && strcmp(zustand, "start")) {
        if (!strcmp(phase, "gruppe") && a->k->l.rest_s != INT32_MIN) {
            l->durch = 2;
            l->durch_s = (uint16_t)(a->k->l.rest_s < 0 ? 0 : a->k->l.rest_s);
        } else if (!strcmp(phase, "aufheizen")) {
            const bool geschaetzt = a->k->l.noch_min && a->k->l.rest_s != INT32_MIN;
            l->durch = geschaetzt ? 4 : 5;
            l->durch_s = geschaetzt ? a->k->l.noch_min : 0;
        } else {
            l->durch = !strcmp(phase, "bereit") ? 3 : 0;
        }
    }
    l->muehle_standby = mr.aus_mit_standby;
    l->matter = a->k->v.matter && a->k->kopplungsdaten;
    l->gekoppelt = a->k->n_controller > 0;
    if (l->matter && !nm_manueller_code(a->k->diskriminator, a->k->passcode, l->code)) l->code[0] = 0;
    if (l->hotspot && !n_kern_wlan_schluessel(a->k, l->schluessel, sizeof l->schluessel)) l->schluessel[0] = 0;
    for (int i = 0; i < NANZ_R_ANZAHL; i++) l->regel[i] = regel_lesen(a->k, (nanz_regel_t)i);
    l->bezug = l->verbunden && s->zustand == RR_Z_BEZUG;
    l->spuel_bereit = a->k->l.spuel_bereit;
    l->vorbr_ms = 0;
    if (l->verbunden && n_regel_vorbrueht(a->r)) {
        const nrg_einst_t *vm = n_regel_einst(a->r, RR_E_VORBRUEHEN_MS), *vp = n_regel_einst(a->r, RR_E_VORBRUEHEN_PAUSE);
        if (vm && vp) l->vorbr_ms = (uint16_t)(vm->wert + vp->wert);
    }
    wartung_lage(a->k, l);
    shots_lage(a->k, &l->shots);
    waage_lage(a, l, &l->shots.waage);
    dosis_lage(a, &l->shots.dosis);
    brauen_lage(a, l, &l->shots.brauen);
    stellen_lage(a, &l->shots.stellen);
    snprintf(l->shots.waage_name, sizeof l->shots.waage_name, "%s", n_waage_eigener_name(a->k));
    n_uhr_lage_t uhr;
    n_uhr_lage(a->k, a->k->ms, &uhr);
    l->uhr.manuell = uhr.manuell;
    l->uhr.gueltig = uhr.gueltig;
    const uint16_t feld[5] = {uhr.stunde, uhr.minute, uhr.tag, uhr.monat, uhr.jahr};    // Reihenfolge wie n_uhr_feld_t
    memcpy(l->uhr.feld, feld, sizeof feld);
    if (a->fehler) {
        l->fehler = a->fehler;
        if (a->k->ms >= NSP_UHR_AB_MS) {        // Uhr gestellt, woher auch immer
            struct tm tm;
            nz_lokal(a->k->ms - (a->jetzt_ms - a->fehler_ms), &tm);
            l->fehler_zeit = true;
            l->tag = (uint8_t)tm.tm_mday;
            l->monat = (uint8_t)(tm.tm_mon + 1);
            l->stunde = (uint8_t)tm.tm_hour;
            l->minute = (uint8_t)tm.tm_min;
        }
        return;
    }
    // Der ESP kam erst nach dem Fehler: Was noch ansteht, ist bekannt, die Zeit nicht
    const uint32_t steht = s->fehler_aktiv | s->fehler_verriegelt;
    for (uint8_t i = 1; i < 32 && !l->fehler; i++)
        if (steht & (1u << i)) l->fehler = i;
}

static void cb_woche_lesen(void *ctx, nanz_woche_t *w)
{
    const n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    nanz_woche_aus_plaenen(k->plan, k->n_plaene, w);
}

static bool cb_woche_schreiben(void *ctx, const nanz_woche_t *w)
{
    n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    char t[96];
    if (!nanz_plaene_aus_woche(k->plan, &k->n_plaene, w)) {
        snprintf(t, sizeof t, "Zeitplan am Display nicht gespeichert: höchstens %d Pläne", NP_MAX);
        nk_journal(k, "plaene", t);
        return false;
    }
    nk_einstellungen_speichern(k);
    snprintf(t, sizeof t, "Pläne am Display gespeichert (%d)", k->n_plaene);
    nk_journal(k, "plaene", t);
    return true;
}

static void cb_kalender(void *ctx, bool an)
{
    n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    char grund[240];
    const char *code = NULL;
    const na_eintrag_t *e = NULL;
    const n_wert_t wert = nw_bool(an);
    (void)nk_absicht(k, "zeitplan_aktiv", &wert, "lokal", grund, sizeof grund, &code, &e);   // Ablehnung steht im Journal
}

static void cb_muehle(void *ctx)
{
    nanz_kern_t *a = ctx;
    if (a->muehle_schalten) a->muehle_schalten(a->muehle_ctx);
}

// Derselbe Weg wie „Erledigt“ in der App
static void cb_wartung_erledigt(void *ctx, int zeile)
{
    n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    char grund[240];
    const char *code = NULL;
    const na_eintrag_t *e = NULL;
    if (zeile < 0 || zeile >= NANZ_WARTUNGEN) return;
    const n_wert_t wert = nw_text(WARTUNG_ART[zeile]);
    (void)nk_absicht(k, "wartung_erledigt", &wert, "lokal", grund, sizeof grund, &code, &e);   // Ablehnung steht im Journal
}

static void cb_reinigung(void *ctx, bool an) { nsv_reinigung(((nanz_kern_t *)ctx)->k, an); }

// Derselbe Weg wie die Regeln der App (Prüfung, Speichern, Journal). Im sicheren Modus wie dort abgelehnt
static void regeln_setzen(nanz_kern_t *a, const char *koerper)
{
    n_json_t j;
    nj_init(&j, 4096);
    n_kern_api(a->k, "PUT", "/api/v1/regeln", NULL, koerper, strlen(koerper), "display", &j);
    nj_frei(&j);
}

static void cb_aus(void *ctx) { (void)n_regel_befehl(((nanz_kern_t *)ctx)->r, RR_B_STANDBY, 0, 0); }
static void cb_beruehrt(void *ctx) { nau_beruehrt(((nanz_kern_t *)ctx)->k); }

static void cb_waage(void *ctx)
{
    nanz_kern_t *a = ctx;
    const uint8_t s = waage_taste(a);
    if ((s != 1 && s != 2) || !a->waage_schalten || nwk_stand(a->k) == NWK_S_GETRENNT) return;
    if (s == 2 && n_waage_bezug(a->k)) return;     // einem laufenden Bezug nimmt niemand das Gewicht
    a->waage_schalten(a->waage_ctx, s == 1);
    a->waage_wunsch = s == 1 ? 2 : 1;
    a->waage_wunsch_ms = a->jetzt_ms;
}

typedef enum { V_AN = 0, V_MS, V_PAUSE } vorbr_t;
static void vorbr_setzen(nanz_kern_t *a, vorbr_t was, int32_t wert)
{
    a->vorbr[was].ziel = wert;
    a->vorbr[was].offen = true;
    a->vorbr[was].falsch = 0;
}

// Geschrieben wird wie über PUT /api/v1/regel/einstellungen/<name>, mit dessen Prüfungen (Grenzen, Sendefreigabe, Verbindung).
// Abgelehnt oder ohne Antwort: Die Seite zeigt wieder den Stand der Hauptplatine
static void vorbr_takt(nanz_kern_t *a)
{
    for (int i = 0; i < VORBR_N; i++) {
        if (!a->vorbr[i].offen) continue;
        if (a->vorbr[i].job) {
            const nrg_job_t *j = n_regel_job(a->r, a->vorbr[i].job);
            if (j && j->stand != NRG_J_FERTIG) continue;
            a->vorbr[i].job = 0;
            // n_regel ordnet die Antwort nur dem Schlüssel zu: Eine verspätete auf den vorigen Wert kann diesen Auftrag beenden.
            // Dann noch einmal senden, höchstens dreimal
            const bool alt = j && j->ergebnis == RR_OK && j->wert != a->vorbr[i].gesendet && ++a->vorbr[i].falsch <= 3;
            if (!alt && (!j || j->ergebnis != RR_OK || a->vorbr[i].gesendet == a->vorbr[i].ziel)) {
                a->vorbr[i].offen = false;
                continue;
            }
        }
        char pfad[64], koerper[32];
        snprintf(pfad, sizeof pfad, "/api/v1/regel/einstellungen/%s", rr_einst_info(VORBR[i])->name);
        snprintf(koerper, sizeof koerper, "{\"wert\":%ld}", (long)a->vorbr[i].ziel);
        n_json_t j;
        nj_init(&j, 512);
        const bool angenommen = n_kern_api(a->k, "PUT", pfad, NULL, koerper, strlen(koerper), "display", &j) == 202;
        nj_frei(&j);
        a->vorbr[i].offen = angenommen;
        a->vorbr[i].gesendet = a->vorbr[i].ziel;
        a->vorbr[i].job = angenommen ? a->k->regel_job : 0;
    }
}

// Tasten 115–141
static void cb_regel(void *ctx, nanz_regel_t regel, int wert)
{
    char k[64];
    if ((int)regel < 0 || regel >= NANZ_R_ANZAHL) return;
    switch (regel_art(regel)) {
    case RA_UHR: snprintf(k, sizeof k, "{\"%s\":\"%02d:%02d\"}", REGEL_ID[regel], wert / 60 % 24, wert % 60); break;
    case RA_SCHALTER: snprintf(k, sizeof k, "{\"%s\":\"%s\"}", REGEL_ID[regel], wert ? "an" : "aus"); break;
    case RA_WAHL:
        if (wert < 1 || wert > 3) return;
        snprintf(k, sizeof k, "{\"%s\":\"%s\"}", REGEL_ID[regel], LED_STANDBY[wert - 1]);
        break;
    case RA_EINHEIT: snprintf(k, sizeof k, "{\"%s\":\"%s\"}", REGEL_ID[regel], wert == 2 ? "F" : "C"); break;
    default: snprintf(k, sizeof k, "{\"%s\":%d}", REGEL_ID[regel], wert); break;
    }
    regeln_setzen(ctx, k);
}

// Taste 7 „°C °F“: Der Kern der Hauptplatine hat schon umgeschaltet, hier wird die Wahl gespeichert
static void cb_einheit(void *ctx)
{
    nanz_kern_t *a = ctx;
    regeln_setzen(a, fahrenheit(a->k) ? "{\"anzeige.temperatur\":\"C\"}" : "{\"anzeige.temperatur\":\"F\"}");
}

// Tasten 105–110
static void cb_muehle_regel(void *ctx, nanz_muehle_regel_t regel, int wert)
{
    nanz_kern_t *a = ctx;
    char k[64];
    if (regel == NANZ_M_DURCHWAERMEN) snprintf(k, sizeof k, "{\"bereitschaft.n_min\":%d}", wert);
    else if (regel == NANZ_M_STANDBY) snprintf(k, sizeof k, "{\"muehle.aus_mit_standby\":\"%s\"}", wert ? "an" : "aus");
    else snprintf(k, sizeof k, "{\"muehle.einschalten\":\"%s\"}", nmu_einschalten_text((nmu_einschalten_t)(wert - 1)));
    regeln_setzen(a, k);
}

static void zusatz(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    nanz_empfang(&((nanz_kern_t *)ctx)->n, typ, nutz, n, ms);
}

// ------------------------------------------------------------------ „Shots“ und Shot-Ziel
static int cb_sh_liste(void *ctx, bool verlauf, int ab, nsh_zeile_t out[NSH_ZEILEN])
{
    return nrz_shots_liste(((nanz_kern_t *)ctx)->k, verlauf, ab, out);
}
static bool cb_sh_shot(void *ctx, uint32_t nr, nsh_shot_t *x) { return nrz_shots_shot(((nanz_kern_t *)ctx)->k, nr, x); }
static bool cb_sh_verwenden(void *ctx, uint32_t id) { return nrz_anwenden(((nanz_kern_t *)ctx)->k, id, "lokal") == 200; }
static bool cb_sh_standard(void *ctx, uint32_t id) { return nrz_shots_standard(((nanz_kern_t *)ctx)->k, id); }
static bool cb_sh_bewerten(void *ctx, uint32_t nr, int n) { return nrz_shots_bewerten(((nanz_kern_t *)ctx)->k, nr, n); }
static int cb_sh_speichern(void *ctx, uint32_t nr)
{
    uint32_t id;
    return nrz_aus_eintrag(((nanz_kern_t *)ctx)->k, nr, &id);
}

// Das Ziel, das gerade gilt: beim Bezug das des laufenden Rezepts, sonst das des aktiven bzw. die Regeln
static bool shot_ziel(const n_kern_t *k, nl_ziel_t *z)
{
    return nl_ziel(k, nl_rezept_jetzt(k, k->l.bezug_aktiv ? k->l.lauf_rezept : k->rz.aktiv), z);
}

static bool rezept_setzen(nanz_kern_t *a, uint32_t id, const char *koerper)
{
    char pfad[40];
    n_json_t j;
    snprintf(pfad, sizeof pfad, "/api/v1/rezepte/%u", (unsigned)id);
    nj_init(&j, 4096);
    const int st = n_kern_api(a->k, "PUT", pfad, NULL, koerper, strlen(koerper), "display", &j);
    nj_frei(&j);
    return st == 200;
}

// ------------------------------------------------------------------ Seite „Rezept“ (99)
// Jede Zeile stellt das auf 31 gewählte Rezept, ohne Wahl das aktive, ohne Rezept die allgemeinen Werte. Was ein Rezept offen lässt, zeigt sie, wie es gerade gilt
#define ENDE_G 30                       // Zielgewicht, wenn noch keines gesetzt ist
#define ST_RUHE_MS 1500                 // so lange nach dem letzten Tipp wird geschrieben
#define ST_WARN (1u << NSH_W_ANZAHL)
#define ST_BIT(w) (1u << (w))
#define ST_MASCHINE (ST_BIT(NSH_W_KAFFEE) | ST_BIT(NSH_W_VORBR) | ST_BIT(NSH_W_PAUSE))
#define DOSIS_DG 180                    // erster Tipp, wenn noch nichts gesetzt ist

static uint16_t dg(double g) { return (uint16_t)(!(g > 0) ? 0 : g > 6000 ? 60000 : lround(g * 10.0)); }     // auch NAN wird 0

static uint16_t einst_ms(const nanz_kern_t *a, uint16_t was)
{
    const nrg_einst_t *e = n_regel_einst(a->r, was);
    return (uint16_t)(e && e->wert > 0 ? e->wert : rr_einst_info(was)->werk);
}

// Aus dem Menü geöffnet, meldet die Hauptplatine für 99 weiter 4 (n_anzeige.c › bloecke_vorab)
static bool st_seite(const nanz_kern_t *a) { return a->n.seite == NSH_S_ZIEL || a->n.seite == NANZ_S_MENUE; }

// Das Rezept, dem 31, 99 und 58 gelten; NULL = allgemein. false = es wurde gewählt und inzwischen gelöscht: dann gilt nichts, auch nicht
// das aktive
static bool gewaehltes(const nanz_kern_t *a, const nrz_rezept_t **rz)
{
    const uint32_t id = a->n.sh.rezept;
    *rz = id ? nrz_rezept(a->k, id) : nrz_aktiv(a->k);
    return !id || *rz;
}

static void stellen_holen(nanz_kern_t *a, nsh_stellen_t *x)
{
    n_kern_t *k = a->k;
    memset(x, 0, sizeof *x);
    const nrz_rezept_t *rz;
    x->weg = !gewaehltes(a, &rz);
    if (x->weg) return;
    x->ende_art = nwk_ende_art(k, rz);
    if (rz) {
        const uint32_t stand = nrz_shots_stand(k);
        if (!a->rz.da || a->rz.id != rz->id || a->rz.stand != stand) {
            memset(&a->rz.r, 0, sizeof a->rz.r);
            a->rz.da = nrz_shots_rezept(k, rz->id, &a->rz.r);
            a->rz.id = rz->id;
            a->rz.stand = stand;
        }
        n_kopieren(x->name, sizeof x->name, a->rz.r.name);
    }
    nl_ziel_t z;
    const bool ziel = !rz || rz->id == k->rz.aktiv ? shot_ziel(k, &z) : nl_ziel(k, rz->id, &z);
    const n_wert_t *soll = &k->wert[RP_W_KESSEL_KAFFEE_SOLL];
    const nrz_vorbr_t v = nrz_vorbr_jetzt(k);
    const uint8_t vb = rz ? a->rz.r.vorbr : 0;
    x->w[NSH_W_DOSIS] = rz && rz->dosis ? rz->dosis : dg(nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN));
    x->w[NSH_W_AUSBEUTE] = rz && rz->ausbeute ? rz->ausbeute : dg(nk_regel_zahl(k, "shot.ausbeute_g", NAN));
    x->w[NSH_W_VON] = (uint16_t)(ziel ? lround(z.von) : 25);
    x->w[NSH_W_BIS] = (uint16_t)(ziel ? lround(z.bis) : 30);
    x->w[NSH_W_KAFFEE] = rz && rz->kaffee ? rz->kaffee : (uint16_t)(soll->art == NW_ZAHL && soll->z > 0 && soll->z < 200 ? lround(soll->z) : 0);
    x->w[NSH_W_VORBR] = vb == 2 ? a->rz.r.vorbr_ms : vb == 1 || !v.da || !v.an ? 0 : v.ms;
    x->w[NSH_W_PAUSE] = vb == 2 ? a->rz.r.pause_ms : einst_ms(a, RR_E_VORBRUEHEN_PAUSE);
}

static void stellen_lage(nanz_kern_t *a, nsh_stellen_t *x)
{
    stellen_holen(a, x);
    const nrz_rezept_t *rz;
    if (gewaehltes(a, &rz) && a->st.geaendert && a->st.id == (rz ? rz->id : 0)) memcpy(x->w, a->st.x.w, sizeof x->w);
}

static void stellen_schreiben(nanz_kern_t *a)
{
    const unsigned b = a->st.geaendert;
    const uint16_t *w = a->st.x.w;
    a->st.geaendert = 0;
    if (!b || (a->st.id && !nrz_rezept(a->k, a->st.id))) return;
    char t[256];
    int n = 0;
#define DAZU(...) (n += snprintf(t + n, sizeof t - (size_t)n, __VA_ARGS__))
    const bool ziel = b & (ST_BIT(NSH_W_VON) | ST_BIT(NSH_W_BIS));
    if (a->st.id) {
        if (b & ST_BIT(NSH_W_DOSIS)) DAZU(",\"dosis_g\":%u.%u", w[NSH_W_DOSIS] / 10u, w[NSH_W_DOSIS] % 10u);
        if (b & ST_BIT(NSH_W_AUSBEUTE)) DAZU(",\"ausbeute_g\":%u.%u", w[NSH_W_AUSBEUTE] / 10u, w[NSH_W_AUSBEUTE] % 10u);
        if (ziel) DAZU(",\"ziel_von_s\":%u,\"ziel_bis_s\":%u", w[NSH_W_VON], w[NSH_W_BIS]);
        if (b & ST_BIT(NSH_W_BIS)) DAZU(",\"ende_s\":null");              // Die Zeitgrenze des Bezugs ist „bis“, wie auf Seite 58
        if (b & ST_BIT(NSH_W_KAFFEE)) DAZU(",\"kaffee_soll\":%u", w[NSH_W_KAFFEE]);
        if (b & (ST_BIT(NSH_W_VORBR) | ST_BIT(NSH_W_PAUSE))) {
            if (w[NSH_W_VORBR]) DAZU(",\"vorbruehen_an\":true,\"vorbruehen_ms\":%u,\"vorbruehen_pause_ms\":%u", w[NSH_W_VORBR], w[NSH_W_PAUSE]);
            else DAZU(",\"vorbruehen_an\":false");
        }
        if (n) {
            t[0] = '{';
            DAZU("}");
            // Wie in der App: Das aktive Rezept gilt sofort mit seinen neuen Werten
            if (rezept_setzen(a, a->st.id, t) && b & ST_MASCHINE && a->k->rz.aktiv == a->st.id) nrz_anwenden(a->k, a->st.id, "lokal");
        }
        n = 0;
    } else {
        if (b & ST_BIT(NSH_W_DOSIS)) DAZU(",\"shot.dosis_doppelt_g\":%u.%u", w[NSH_W_DOSIS] / 10u, w[NSH_W_DOSIS] % 10u);
        if (b & ST_BIT(NSH_W_AUSBEUTE)) DAZU(",\"shot.ausbeute_g\":%u.%u", w[NSH_W_AUSBEUTE] / 10u, w[NSH_W_AUSBEUTE] % 10u);
        if (ziel) DAZU(",\"%s\":%u,\"%s\":%u", NL_ZIEL_ID[0], w[NSH_W_VON], NL_ZIEL_ID[1], w[NSH_W_BIS]);
        if (b & ST_BIT(NSH_W_KAFFEE)) {
            char grund[240];
            const char *code = NULL;
            const na_eintrag_t *e = NULL;
            const n_wert_t wert = nw_zahl(w[NSH_W_KAFFEE]);
            (void)nk_absicht(a->k, "soll_kaffee", &wert, "lokal", grund, sizeof grund, &code, &e);   // Ablehnung steht im Journal
        }
        if (b & ST_BIT(NSH_W_VORBR)) vorbr_setzen(a, V_AN, w[NSH_W_VORBR] > 0);
        if (b & ST_BIT(NSH_W_VORBR) && w[NSH_W_VORBR]) vorbr_setzen(a, V_MS, w[NSH_W_VORBR]);
        if (b & ST_BIT(NSH_W_PAUSE)) vorbr_setzen(a, V_PAUSE, w[NSH_W_PAUSE]);
    }
    if (b & ST_WARN && (!a->st.id || a->st.id == a->k->rz.aktiv)) DAZU(",\"%s\":%d", NL_ZIEL_ID[2], (int)a->st.warn);
#undef DAZU
    if (!n) return;
    t[0] = '{';
    snprintf(t + n, sizeof t - (size_t)n, "}");
    regeln_setzen(a, t);
}

static void stellen_takt(nanz_kern_t *a)
{
    if (a->st.geaendert && (a->jetzt_ms - a->st.ms >= ST_RUHE_MS || !st_seite(a))) stellen_schreiben(a);
}

// Ein Schritt aufs Raster: 18,2 g wird 18,5 bzw. 18,0. Außerhalb der Grenzen geht es nur zurück
static int schritt(int ist, int raster, int richtung, int lo, int hi)
{
    int neu = richtung > 0 ? (ist / raster + 1) * raster : (ist - 1) / raster * raster;
    if (richtung > 0 && neu > hi) neu = ist > hi ? ist : hi;
    if (richtung < 0 && neu < lo) neu = ist < lo ? ist : lo;
    return neu;
}

static bool ziel_tipp(nanz_kern_t *a, bool bis, int richtung)
{
    uint16_t *x = a->st.x.w;
    double w[NL_ZIEL_WERTE] = {x[NSH_W_VON], x[NSH_W_BIS], a->st.warn}, bereich[NL_ZIEL_WERTE][2];
    for (int i = 0; i < NL_ZIEL_WERTE; i++) {
        int idx;
        const nv_regel_t *r = nv_regel(&a->k->v, NL_ZIEL_ID[i], &idx);
        bereich[i][0] = r ? r->lo : 0;
        bereich[i][1] = r ? r->hi : 0;
    }
    uint8_t mit;
    int grenze;
    if (!nl_ziel_schritt(w, bis, richtung, bereich, &mit, &grenze)) return false;
    if (x[NSH_W_BIS] != (uint16_t)w[1]) a->st.geaendert |= ST_BIT(NSH_W_BIS);
    if (x[NSH_W_VON] != (uint16_t)w[0]) a->st.geaendert |= ST_BIT(NSH_W_VON);
    x[NSH_W_VON] = (uint16_t)w[0];
    x[NSH_W_BIS] = (uint16_t)w[1];
    if (mit & 4u) a->st.warn = w[2], a->st.geaendert |= ST_WARN;
    return true;
}

// Tasten 228–241
static void cb_sh_wert(void *ctx, nsh_wert_t was, int richtung)
{
    nanz_kern_t *a = ctx;
    n_kern_t *k = a->k;
    const nrz_rezept_t *rz;
    if (!gewaehltes(a, &rz)) return;
    const uint32_t id = rz ? rz->id : 0;
    if (a->st.geaendert && a->st.id != id) stellen_schreiben(a);
    if (!a->st.geaendert) {
        stellen_holen(a, &a->st.x);
        a->st.id = id;
        a->st.warn = nk_regel_zahl(k, NL_ZIEL_ID[2], NAN);
        a->st.dosis = a->st.x.w[NSH_W_DOSIS], a->st.ausbeute = a->st.x.w[NSH_W_AUSBEUTE];
    }
    uint16_t *w = &a->st.x.w[was];
    const int ist = *w;
    int neu = ist;
    switch (was) {
    case NSH_W_DOSIS:
    case NSH_W_AUSBEUTE: {
        const bool dosis = was == NSH_W_DOSIS;
        int idx;
        const nv_regel_t *r = nv_regel(&k->v, dosis ? "shot.dosis_doppelt_g" : "shot.ausbeute_g", &idx);
        if (!r) return;
        const bool frei = dosis && id;                    // im Rezept auch das Einersieb
        const int lo = frei ? 50 : (int)lround(r->lo * 10.0), hi = frei ? 300 : (int)lround(r->hi * 10.0);
        neu = !ist ? (dosis ? DOSIS_DG : 10 * ENDE_G) : schritt(ist, dosis ? 5 : 10, richtung, lo, hi);
        break;
    }
    case NSH_W_VON:
    case NSH_W_BIS:
        if (ziel_tipp(a, was == NSH_W_BIS, richtung)) a->st.ms = a->jetzt_ms;
        return;
    case NSH_W_KAFFEE: {
        const rp_absicht_def_t *d = &rp_absichten[RP_A_SOLL_KAFFEE];
        if (!ist) return;
        neu = schritt(ist, 1, richtung, (int)d->min, (int)d->max);
        break;
    }
    case NSH_W_VORBR:
    case NSH_W_PAUSE: {
        const bool pause = was == NSH_W_PAUSE;
        const rr_einst_info_t *i = rr_einst_info(pause ? RR_E_VORBRUEHEN_PAUSE : RR_E_VORBRUEHEN_MS);
        if (!id && !nrz_vorbr_jetzt(k).da) return;        // noch nicht gelesen oder vor 1.12: nichts überschreiben, was niemand kennt
        if (pause && !a->st.x.w[NSH_W_VORBR]) return;
        // Unter der kleinsten Zeit ist das Vorbrühen aus, von dort geht es mit ihr wieder an
        if (!pause && richtung < 0 && ist <= i->min) neu = 0;
        else neu = !ist ? (richtung > 0 ? (int)i->min : 0) : schritt(ist, VORBR_SCHRITT_MS, richtung, (int)i->min, (int)i->max);
        break;
    }
    default: return;
    }
    if (neu == ist) return;
    *w = (uint16_t)neu;
    a->st.geaendert |= ST_BIT(was);
    if (was == NSH_W_AUSBEUTE || !a->st.dosis) a->st.dosis = a->st.x.w[NSH_W_DOSIS], a->st.ausbeute = a->st.x.w[NSH_W_AUSBEUTE];
    if (was == NSH_W_DOSIS && a->st.ausbeute && nwk_ende_art(k, rz) == NWG_ART_VERHAELTNIS) {
        // Brew Ratio: Das Verhältnis bleibt. Gerechnet ab dem ersten Tipp, sonst summieren sich die Rundungen
        const int mit = (a->st.ausbeute * neu + a->st.dosis / 2) / a->st.dosis;
        a->st.x.w[NSH_W_AUSBEUTE] = (uint16_t)(mit < 100 ? 100 : mit > 2000 ? 2000 : mit);
        a->st.geaendert |= ST_BIT(NSH_W_AUSBEUTE);
    }
    a->st.ms = a->jetzt_ms;
}

// Seite 31; id 0 = das aktive, sonst was ohne Rezept gilt
static bool cb_sh_rezept(void *ctx, uint32_t id, nsh_rezept_t *r)
{
    nanz_kern_t *a = ctx;
    const nrz_rezept_t *rz = id ? NULL : nrz_aktiv(a->k);
    if (id || rz) return nrz_shots_rezept(a->k, rz ? rz->id : id, r);
    nsh_stellen_t x;
    stellen_lage(a, &x);
    const uint16_t *w = x.w;
    *r = (nsh_rezept_t){.aktiv = true, .kaffee = (uint8_t)w[NSH_W_KAFFEE], .vorbr = w[NSH_W_VORBR] ? 2 : 1, .vorbr_ms = w[NSH_W_VORBR],
                        .pause_ms = w[NSH_W_PAUSE], .von = (uint8_t)w[NSH_W_VON], .bis = (uint8_t)w[NSH_W_BIS], .dosis = w[NSH_W_DOSIS],
                        .ausbeute = w[NSH_W_AUSBEUTE], .ende_art = x.ende_art};
    return !x.weg;
}

// Taste 179: ein Rezept mit allem, was gerade gilt, ausdrücklich gesetzt, damit es später nicht mit dem Allgemeinen wandert. Aktiv wird
// es erst mit „Verwenden“
static int cb_sh_neu(void *ctx, const char *wort, uint32_t *id)
{
    nanz_kern_t *a = ctx;
    n_kern_t *k = a->k;
    stellen_schreiben(a);
    nsh_stellen_t x;
    stellen_holen(a, &x);
    const nrz_rezept_t *akt = nrz_aktiv(k);
    const uint16_t *w = x.w;
    const rp_absicht_def_t *soll = &rp_absichten[RP_A_SOLL_KAFFEE];
    char t[320];
    int n = snprintf(t, sizeof t, "{\"ziel_von_s\":%u,\"ziel_bis_s\":%u,\"ende_art\":\"%s\"", w[NSH_W_VON], w[NSH_W_BIS], nwk_art_text(x.ende_art));
#define DAZU(...) (n += snprintf(t + n, sizeof t - (size_t)n, __VA_ARGS__))
    if (w[NSH_W_DOSIS]) DAZU(",\"dosis_g\":%u.%u", w[NSH_W_DOSIS] / 10u, w[NSH_W_DOSIS] % 10u);
    if (w[NSH_W_AUSBEUTE]) DAZU(",\"ausbeute_g\":%u.%u", w[NSH_W_AUSBEUTE] / 10u, w[NSH_W_AUSBEUTE] % 10u);
    if (w[NSH_W_KAFFEE] >= soll->min && w[NSH_W_KAFFEE] <= soll->max) DAZU(",\"kaffee_soll\":%u", w[NSH_W_KAFFEE]);
    if (w[NSH_W_VORBR]) DAZU(",\"vorbruehen_an\":true,\"vorbruehen_ms\":%u,\"vorbruehen_pause_ms\":%u", w[NSH_W_VORBR], w[NSH_W_PAUSE]);
    else if ((akt && a->rz.r.vorbr) || nrz_vorbr_jetzt(k).da) DAZU(",\"vorbruehen_an\":false");
    // Ohne eigene Zeitgrenze endet es bei „bis“
    const int ende_s = nwk_ende_s(k, akt);
    if ((x.ende_art == NWG_ART_ZEIT || x.ende_art == NWG_ART_ZUERST) && ende_s != w[NSH_W_BIS]) DAZU(",\"ende_s\":%d", ende_s);
    // Doppelt getippt oder gleich noch einmal: dasselbe
    const uint32_t crc = nsp_crc32(0, t, (size_t)n);
    if (a->neu.id && a->neu.crc == crc && a->neu.stand == nrz_shots_stand(k) && nrz_rezept(k, a->neu.id)) {
        *id = a->neu.id;
        return 200;
    }
    const int nr = nrz_freie_nummer(k, wort);
    if (!nr) return 503;
    DAZU(",\"kurzname\":\"%s %d\"}", wort, nr);
#undef DAZU
    *id = k->rz.naechste_id;
    n_json_t j;
    nj_init(&j, 4096);
    const int st = n_kern_api(k, "POST", "/api/v1/rezepte", NULL, t, strlen(t), "display", &j);
    nj_frei(&j);
    if (st == 201) a->neu.id = *id, a->neu.crc = crc, a->neu.stand = nrz_shots_stand(k);
    return st;
}

// Taste 160, nach der Rückfrage. Temperatur und Vorbrühen bleiben, wie die Hauptplatine sie hat, das Ende kommt wieder aus „Ohne Rezept“
static bool cb_sh_loeschen(void *ctx, uint32_t id)
{
    nanz_kern_t *a = ctx;
    if (a->st.geaendert && a->st.id == id) a->st.geaendert = false;     // ein Tipp auf 99, der noch nicht geschrieben ist, gehört dazu
    char pfad[48];
    snprintf(pfad, sizeof pfad, "/api/v1/rezepte/%u/loeschen", (unsigned)id);
    n_json_t j;
    nj_init(&j, 256);
    const int st = n_kern_api(a->k, "POST", pfad, NULL, "", 0, "display", &j);
    nj_frei(&j);
    return st == 200 || st == 404;                                      // schon weg ist auch weg
}

static void cb_uhr_quelle(void *ctx, bool manuell) { n_uhr_quelle(((nanz_kern_t *)ctx)->k, manuell); }
static void cb_uhr_aendern(void *ctx, int feld, int delta)
{
    n_kern_t *k = ((nanz_kern_t *)ctx)->k;
    n_uhr_aendern(k, k->ms, (n_uhr_feld_t)feld, delta);
}

static void shots_lage(const n_kern_t *k, nsh_lage_t *l)
{
    const nrz_t *z = &k->rz;
    l->echt = true;
    l->da = z->geladen && !z->aus;
    if (l->da) l->stand = nrz_shots_stand(k);
    l->voll = z->n_r >= NRZ_REZEPTE_MAX;
    l->shot_nr = z->neu_nr;
    l->shot_alter_s = z->neu_nr ? (int32_t)((k->ms - z->neu_ms) / 1000) : -1;
    l->anw_id = z->anw.id;
    if (z->anw.id) {
        // abwarten: Standardrezept nach dem Einschalten, es wartet auf die Hauptplatine und nicht auf einen Bezug
        if (z->anw.stand == NRZ_A_WARTET) l->anw = z->anw.abwarten ? NSH_A_LAEUFT : NSH_A_WARTET;
        else if (z->anw.stand == NRZ_A_LAEUFT) l->anw = NSH_A_LAEUFT;
        else if (z->anw.stand == NRZ_A_FERTIG) {
            l->anw = NSH_A_OK;
            for (int i = 0; i < NRZ_T_ANZAHL; i++)
                if (z->anw.lage[i] == NRZ_L_FEHLER) l->anw = NSH_A_FEHLER;
        }
    }
    nl_ziel_t ziel;
    if (shot_ziel(k, &ziel) && ziel.von >= 10 && ziel.bis <= 60) {
        l->ziel_von = (uint8_t)lround(ziel.von);
        l->ziel_bis = (uint8_t)lround(ziel.bis);
    }
    const int sprache = k->rg ? nspr_sprache(k->rg) : -1;
    l->sprache = (uint8_t)(sprache < 0 ? 2 : sprache);
    l->fahrenheit = fahrenheit(k);
    l->taste = !strcmp(nk_regel_text(k, "anzeige.shots_taste", "an"), "an");
    l->gesenkt = nau_gesenkt(k);
}

// Kaffeemehl, mit dem ein Rezept rechnet, in 0,1 g. 0 = keins eingestellt
static uint16_t dosis_von(n_kern_t *k, const nrz_rezept_t *rz) { return rz && rz->dosis ? (uint16_t)rz->dosis : dg(nk_regel_zahl(k, "shot.dosis_doppelt_g", NAN)); }

// Bezug mit Waage und „Ende des Bezugs“. Beim geführten Rückspülen gehört Seite 3 der Anleitung
static void waage_lage(const nanz_kern_t *a, const nanz_lage_t *n, nsh_waage_t *l)
{
    n_kern_t *k = a->k;
    nwk_anzeige_t w;
    nwk_anzeige(k, &w);
    const bool spuelen = k->l.reinigung_an;
    l->bezug = n->bezug;
    l->da = w.da && !spuelen;
    l->bereit = w.bereit && !spuelen;
    l->weg = w.null_weg || spuelen;
    l->misst = w.misst && !spuelen;
    l->hand = w.von_hand;
    l->hinweis = spuelen ? 0 : w.hinweis;
    l->tasten = n->fw_platine >= NSH_FW_BEZUG_TASTEN;
    l->art = w.art;
    l->zeit_s = (uint16_t)(a->r->status.bezug_ds / 10);
    l->netto_dg = dg(w.netto_cg / 100.0);
    l->ziel_dg = dg(w.ziel_cg / 100.0);
    l->dosis_dg = dg(w.dosis_g);
    const nrz_rezept_t *rz;
    if (!gewaehltes(a, &rz)) return;
    l->ende_art = nwk_ende_art(k, rz);
    l->ende_dg = rz && rz->ausbeute ? (uint16_t)rz->ausbeute : dg(nk_regel_zahl(k, "shot.ausbeute_g", NAN));
    l->ende_s = (uint16_t)nwk_ende_s(k, rz);
    l->ende_dosis_dg = dosis_von(k, rz);
}

// Seite „Dosis“. Eine gewogene Dosis gilt dem aktiven Rezept; steht ein anderes da, zeigt sie dessen Werte und übernimmt nichts
static void dosis_lage(const nanz_kern_t *a, nsh_dosis_t *d)
{
    n_kern_t *k = a->k;
    memset(d, 0, sizeof *d);
    const nrz_rezept_t *rz;
    if (gewaehltes(a, &rz)) {
        d->aktiv = !rz || rz->id == k->rz.aktiv;
        nwk_anzeige_t w;
        nwk_anzeige(k, &w);
        d->gewogen = d->aktiv && w.dosis_gewogen;
        d->dosis_dg = d->gewogen ? dg(w.dosis_g) : dosis_von(k, rz);
        d->ziel_dg = d->aktiv ? dg(w.ziel_cg / 100.0) : rz && rz->ausbeute ? (uint16_t)rz->ausbeute : dg(nk_regel_zahl(k, "shot.ausbeute_g", NAN));
    }
    if (!a->zwei_stand) return;
    nwz_stand_t s = {0};
    a->zwei_stand(a->zwei_ctx, &s);
    d->lage = s.lage, d->wert = s.wert, d->ruhig = s.ruhig;
    d->leer_dg = dg(s.leer_cg / 100.0);
    if (!s.wert) return;
    d->netto_dg = dg(s.netto_cg / 100.0), d->brutto_dg = dg(s.brutto_cg / 100.0);
    d->passt = nwk_dosis_passt(k, d->netto_dg / 10.0);
    d->steht = d->gewogen && abs((int)d->dosis_dg - (int)d->netto_dg) <= 1;
}

static void cb_sh_dosis(void *ctx, int richtung)
{
    nanz_kern_t *a = ctx;
    nsh_dosis_t d;
    dosis_lage(a, &d);
    if (d.aktiv) nwk_dosis(a->k, d.dosis_dg ? (d.dosis_dg + richtung) / 10.0 : DOSIS_DG / 10.0);
}

static void cb_sh_dosis_nehmen(void *ctx)
{
    nanz_kern_t *a = ctx;
    nsh_dosis_t d;
    dosis_lage(a, &d);
    if (d.aktiv && d.wert && d.ruhig && d.passt) nwk_dosis(a->k, d.netto_dg / 10.0);
}

static uint8_t cb_sh_dosis_leer(void *ctx)
{
    nanz_kern_t *a = ctx;
    return a->zwei_wunsch ? a->zwei_wunsch(a->zwei_ctx, NWZ_W_LEER) : NWZ_OK;
}

static void cb_sh_dosis_an(void *ctx)
{
    nanz_kern_t *a = ctx;
    if (a->zwei_wunsch) a->zwei_wunsch(a->zwei_ctx, NWZ_W_AN);
}

// Solange „Dosis“ steht, bleibt die zweite Waage verbunden. Einschalten nur auf Tipp oder an ihrer Taste: Nach „an“ schaltet sie sich ohne
// Sparmodus nach jeder Selbstabschaltung wieder ein und leerte so ihren Akku
static void dosis_takt(nanz_kern_t *a)
{
    if (!a->zwei_stand || !a->zwei_wunsch) return;
    if (a->n.seite != NSH_S_DOSIS) {
        a->zwei_ms = INT64_MIN / 2;
        return;
    }
    if (a->jetzt_ms - a->zwei_ms < 1000) return;
    a->zwei_ms = a->jetzt_ms;
    a->zwei_wunsch(a->zwei_ctx, NWZ_W_HALTEN);
}

// „Automatik“ und − + im Bezug gelten nur für diesen
// ------------------------------------------------------------------ Geführter Kaffee nach Brew Ratio (n_brauen.c)
#define BR_TAKT_MS 100
#define BR_LUECKE_MS 5000              // so lange darf die Hauptplatine schweigen

static bool ratio(n_kern_t *k) { return nwk_ende_art(k, nrz_aktiv(k)) == NWG_ART_VERHAELTNIS; }

static void brauen_lage(const nanz_kern_t *a, const nanz_lage_t *n, nsh_brauen_t *x)
{
    n_kern_t *k = a->k;
    memset(x, 0, sizeof *x);
    if (!a->zwei_stand || !a->zwei_wunsch || !ratio(k)) return;
    x->akku = n_waage_akku_warnung(k, NWK_SIEB) ? NSH_AKKU_SIEB : n_waage_akku_warnung(k, NWK_TASSE) ? NSH_AKKU_TASSE : 0;
    nwz_stand_t s = {0};
    a->zwei_stand(a->zwei_ctx, &s);
    // Aufgeheizt und durchgewärmt: Sonst steht an der Stelle die Restzeit
    x->start = s.lage != NWZ_S_KEINE && n->verbunden && !n->shots.gesenkt && (n->durch == 3 || !n->durch) && !k->l.reinigung_an;
    const nbr_t *b = &a->br;
    if (!b->stand) return;
    const nrz_rezept_t *rz = nrz_aktiv(k);
    nwk_anzeige_t w;
    nwk_anzeige(k, &w);
    x->stand = b->stand, x->zu = b->zu;
    x->gewogen = b->gewogen && w.dosis_gewogen;
    nwk_sieb(k, &x->soll_dg);
    x->raus_dg = rz && rz->ausbeute ? (uint16_t)rz->ausbeute : dg(nk_regel_zahl(k, "shot.ausbeute_g", NAN));
    if (b->stand == NBR_WIEGEN) x->netto_dg = dg(b->netto_cg / 100.0), x->passt = nbr_passt(b->netto_cg, x->soll_dg);
    x->frei = nbr_frei(b);
    x->hand = b->hand && w.dosis_gewogen;
    if (x->gewogen || x->hand) x->dosis_dg = dg(w.dosis_g), x->ziel_dg = dg(w.ziel_cg / 100.0);
    if (b->sieb >= 0 && b->sieb < a->siebe.n) n_kopieren(x->name, sizeof x->name, a->siebe.s[b->sieb].name);
}

static void brauen_tun(nanz_kern_t *a, int tun)
{
    if (tun & NBR_T_AN) a->zwei_wunsch(a->zwei_ctx, NWZ_W_AN);
    if (tun & NBR_T_DOSIS) nwk_dosis(a->k, a->br.dosis_cg / 100.0);
    if (tun & NBR_T_MERKEN && a->zwei_merken) a->zwei_merken(a->zwei_ctx, a->br.leer_cg);
    if (tun & NBR_T_AUS) a->zwei_wunsch(a->zwei_ctx, NWZ_W_AUS);
    // „Nur zum Mahlen“ schaltet die Automatik selbst, sie muss die Mühle danach auch wieder ausschalten (n_muehle.h)
    a->k->mahlen = nbr_mahlt(&a->br, a->k->mahlen, a->jetzt_ms, (int32_t)lround(1000 * nk_regel_zahl(a->k, "muehle.nachlauf_s", 60)));
    if (tun & NBR_T_MUEHLE && a->muehle_stand && a->muehle_schalten && a->muehle_stand(a->muehle_ctx) == 1) {
        nmu_regeln_t r;
        nmu_kern_regeln(a->k, &r);
        if (r.einschalten != NMU_EIN_BEDARF) a->muehle_schalten(a->muehle_ctx);
    }
}

static void cb_brauen(void *ctx, nanz_brauen_t tat)
{
    nanz_kern_t *a = ctx;
    if (!a->zwei_wunsch) return;
    int tun = 0;
    if (tat == NANZ_BR_START) {
        nwk_dosis(a->k, NAN);          // die vorige gilt nicht mehr
        nbr_start(&a->br, a->jetzt_ms);
        a->br_ms = a->br_eben_ms = INT64_MIN / 2;
        a->br_da_ms = a->jetzt_ms;
    } else if (tat == NANZ_BR_WEITER) nbr_weiter(&a->br, a->jetzt_ms);
    else if (tat == NANZ_BR_MINUS || tat == NANZ_BR_PLUS) {
        uint16_t soll;
        nwk_sieb(a->k, &soll);
        tun = nbr_hand(&a->br, soll, tat == NANZ_BR_PLUS ? 1 : -1, a->jetzt_ms);
    }
    else tun = nbr_ende(&a->br);
    brauen_tun(a, tun);
}

static void brauen_takt(nanz_kern_t *a)
{
    const int64_t ms = a->jetzt_ms;
    if (!a->br.stand || ms - a->br_ms < BR_TAKT_MS) return;
    a->br_ms = ms;
    if (ms - a->br_eben_ms >= 1000) {
        a->br_eben_ms = ms;
        a->siebe.n = 0;
        if (a->zwei_siebe) a->zwei_siebe(a->zwei_ctx, &a->siebe);
        a->zwei_wunsch(a->zwei_ctx, NWZ_W_HALTEN);
    }
    nbr_ein_t e = {.ms = ms, .siebe = &a->siebe};
    a->zwei_stand(a->zwei_ctx, &e.w);
    e.wunsch = nwk_sieb(a->k, &e.soll_dg);
    nwk_maschine_t m;
    const bool da = n_waage_maschine(a->k, &m) && eigene_software(a);
    if (da) a->br_da_ms = ms;
    e.hebel = da && (m.hebel || m.bezug);
    e.bereit = ratio(a->k) && (da ? !m.standby : ms - a->br_da_ms < BR_LUECKE_MS);
    brauen_tun(a, nbr_takt(&a->br, &e));
}

static void cb_sh_von_hand(void *ctx) { nwk_von_hand(((nanz_kern_t *)ctx)->k); }
static void cb_sh_gramm(void *ctx, int richtung) { nwk_ziel_schritt(((nanz_kern_t *)ctx)->k, richtung); }

// Seite 58 ändert dasselbe Rezept wie 99, ohne Rezept die allgemeinen Regeln. Wer nach Gewicht enden will, bekommt ein Zielgewicht, falls
// noch keins gesetzt ist, bei Brew Ratio auch die Dosis: Ohne beides gibt es kein Verhältnis
static void cb_sh_ende_art(void *ctx, int art)
{
    nanz_kern_t *a = ctx;
    stellen_schreiben(a);
    const bool ratio = art == NWG_ART_VERHAELTNIS, gewicht = ratio || art == NWG_ART_GEWICHT || art == NWG_ART_ZUERST;
    const nrz_rezept_t *rz;
    if (!gewaehltes(a, &rz)) return;
    const uint16_t regel_dosis = dg(nk_regel_zahl(a->k, "shot.dosis_doppelt_g", NAN)), dosis = rz && rz->dosis ? rz->dosis : regel_dosis ? regel_dosis : DOSIS_DG;
    const int ziel = ratio ? 2 * dosis : 10 * ENDE_G;
    char t[160];
    int n = snprintf(t, sizeof t, rz ? "{\"ende_art\":\"%s\"" : "{\"shot.ende_art\":\"%s\"", nwk_art_text(art));
    if (gewicht && (rz ? !rz->ausbeute : isnan(nk_regel_zahl(a->k, "shot.ausbeute_g", NAN))))
        n += snprintf(t + n, sizeof t - (size_t)n, ",\"%sausbeute_g\":%d.%d", rz ? "" : "shot.", ziel / 10, ziel % 10);
    if (ratio && (rz ? !rz->dosis : !regel_dosis)) n += snprintf(t + n, sizeof t - (size_t)n, ",\"%s\":%d.%d", rz ? "dosis_g" : "shot.dosis_doppelt_g", dosis / 10, dosis % 10);
    snprintf(t + n, sizeof t - (size_t)n, "}");
    if (rz) rezept_setzen(a, rz->id, t);
    else regeln_setzen(a, t);
}

static void cb_sh_ende_ziel(void *ctx, bool zeit, int richtung)
{
    nanz_kern_t *a = ctx;
    stellen_schreiben(a);
    const char *id = zeit ? "shot.ende_s" : "shot.ausbeute_g";
    int idx;
    const nv_regel_t *r = nv_regel(&a->k->v, id, &idx);
    const nrz_rezept_t *rz;
    if (!r || !gewaehltes(a, &rz)) return;
    const int dosis = dosis_von(a->k, rz);
    if (!zeit && nwk_ende_art(a->k, rz) == NWG_ART_VERHAELTNIS && dosis) {
        // Brew Ratio: Die Zeile zeigt das Verhältnis, ein Tipp ist 0,1. Gerechnet ab dem gerundeten, sonst käme − bei 1 : 2,103 nicht voran
        const int ist = rz && rz->ausbeute ? rz->ausbeute : dg(nk_regel_zahl(a->k, id, NAN));
        const int v = (ist ? (ist * 10 + dosis / 2) / dosis : 20) + (ist ? richtung : 0), g = (v * dosis + 5) / 10;
        if (v < 10 || g < lround(r->lo * 10.0) || g > lround(r->hi * 10.0)) return;
        char q[48];
        snprintf(q, sizeof q, "{\"%s\":%d.%d}", rz ? "ausbeute_g" : id, g / 10, g % 10);
        if (rz) rezept_setzen(a, rz->id, q);
        else regeln_setzen(a, q);
        return;
    }
    // Die Zeitgrenze eines Rezepts ist sein „bis“ (10–60 s, über „von“). Ohne Shot-Ziel im Rezept steht sie für sich
    const bool bis = rz && zeit && rz->bis;
    const double alt = !rz ? nk_regel_zahl(a->k, id, NAN) : zeit ? nwk_ende_s(a->k, rz) : rz->ausbeute ? rz->ausbeute / 10.0 : NAN;
    double neu = isnan(alt) ? (zeit ? 35 : ENDE_G) : richtung > 0 ? floor(alt + 1e-6) + 1 : ceil(alt - 1e-6) - 1;    // auf ganze
    if (neu < r->lo) neu = r->lo;
    if (neu > r->hi) neu = r->hi;
    if (bis && neu <= rz->von) neu = rz->von + 1;
    if (bis && neu > 60) neu = 60;
    if (neu == alt) return;
    char t[64];
    if (rz) {
        snprintf(t, sizeof t, bis ? "{\"ziel_bis_s\":%d,\"ende_s\":null}" : zeit ? "{\"ende_s\":%d}" : "{\"ausbeute_g\":%d}", (int)neu);
        rezept_setzen(a, rz->id, t);
        return;
    }
    snprintf(t, sizeof t, "{\"%s\":%d}", id, (int)neu);
    regeln_setzen(a, t);
}

nanz_kern_t *nanz_kern_neu(n_kern_t *k, n_regel_t *r)
{
    static const nanz_anbindung_t anb = {NULL, cb_senden, cb_lage, cb_woche_lesen, cb_woche_schreiben, cb_kalender, cb_muehle, cb_muehle_regel,
                                        cb_regel, cb_wlan_oeffnen, cb_kopplung_starten, cb_wartung_erledigt, cb_reinigung, cb_einheit,
                                        {NULL, cb_sh_liste, cb_sh_rezept, cb_sh_shot, cb_sh_verwenden, cb_sh_standard,
                                         cb_sh_bewerten, cb_sh_speichern, cb_sh_wert, cb_sh_von_hand, cb_sh_gramm, cb_sh_ende_art, cb_sh_ende_ziel, cb_sh_neu, cb_sh_loeschen,
                                         cb_sh_dosis, cb_sh_dosis_nehmen, cb_sh_dosis_leer, cb_sh_dosis_an},
                                        cb_uhr_quelle, cb_uhr_aendern, cb_waage, cb_beruehrt, cb_aus, cb_brauen};
    nanz_kern_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->k = k;
    a->r = r;
    a->info_ms = a->licht_ms = INT64_MIN / 2;
    a->ereignisse = r->ereignis_n;
    nanz_init(&a->n, &anb);
    a->n.a.ctx = a;
    a->n.a.shots.ctx = a;
    if (!n_regel_zusatz(r, zusatz, a)) {
        free(a);
        return NULL;
    }
    return a;
}

void nanz_kern_takt(nanz_kern_t *a, int64_t ms)
{
    if (!a) return;
    a->jetzt_ms = ms;
    while (a->ereignisse < a->r->ereignis_n) {
        const nrg_ereignis_t *e = n_regel_ereignis(a->r, ++a->ereignisse);   // NULL = schon verdrängt
        if (!e || e->e.art != RR_EV_FEHLER || !e->e.b || e->e.a <= 0 || e->e.a >= 32) continue;
        a->fehler = (uint8_t)e->e.a;
        a->fehler_ms = e->ms;
    }
    n_regel_kalender(a->r, a->k->plaene_aktiv);   // n_regel sendet es nur an die eigene Software der Originalplatine
    if (eigene_software(a) && ms - a->info_ms >= INFO_MS) {
        a->info_ms = ms;
        info_holen(a);
    }
    // Erst mit einem STATUS: sonst ginge zuerst ein Wert aus der leeren Lage hinaus
    if (eigene_software(a) && ms - a->licht_ms >= NANZ_LAGE_MS) {
        a->licht_ms = ms;
        n_regel_licht(a->r, licht_arg(a));
        n_regel_schoner(a->r, schoner_arg(a));
    }
    stellen_takt(a);
    vorbr_takt(a);
    dosis_takt(a);
    brauen_takt(a);
    nanz_takt(&a->n, ms);
}

void nanz_kern_update(nanz_kern_t *a, bool neuer)
{
    if (a) a->update = neuer;
}

void nanz_kern_muehle(nanz_kern_t *a, void *ctx, uint8_t (*stand)(void *ctx), void (*schalten)(void *ctx))
{
    if (!a) return;
    a->muehle_ctx = ctx;
    a->muehle_stand = stand;
    a->muehle_schalten = schalten;
}

void nanz_kern_waage(nanz_kern_t *a, void *ctx, void (*schalten)(void *ctx, bool an))
{
    if (!a) return;
    a->waage_ctx = ctx;
    a->waage_schalten = schalten;
}

void nanz_kern_dosis(nanz_kern_t *a, void *ctx, void (*stand)(void *ctx, nwz_stand_t *s), uint8_t (*wunsch)(void *ctx, uint8_t was),
                     void (*siebe)(void *ctx, nbr_siebe_t *l), void (*merken)(void *ctx, int32_t leer_cg))
{
    if (!a) return;
    a->zwei_ctx = ctx;
    a->zwei_stand = stand;
    a->zwei_wunsch = wunsch;
    a->zwei_siebe = siebe;
    a->zwei_merken = merken;
}

void nanz_kern_frei(nanz_kern_t *a) { free(a); }
