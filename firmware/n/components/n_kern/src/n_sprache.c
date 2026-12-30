// Sprache des großen Displays nachziehen. Beschreibung in n_sprache.h.
#include "n_sprache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_api_flash.h"
#include "n_display_roh.h"
#include "n_intern.h"
#include "n_regel.h"

#define VP_SEITENBILD 0x00A6u
#define VP_SEITE 0x0084u
#define VP_SPRACHE 0x1100u
#define VP_PUFFER 0x8000u
#define SEITE_UPDATE 88
#define SEITE_SPRACHWAHL 11
#define NUTZ 116                        // Byte je Rahmen, dann sind es 124: eine Nachricht an die Hauptplatine
#define LESEN 240                       // Byte je Leseauftrag
#define PORTION 40                      // Rahmen, dann werden die OK gezählt
#define FENSTER 3                       // am Gerät bewährt (display_update.py)
#define VERSUCHE 6                      // je Austausch
#define NACHBESSERN 8                   // falsch angekommene Stellen je Seite
#define AUFTRAG_MS 15000                // so lange darf das Display ein Seitenbild auspacken
#define WACH_MS 1500                    // der Roh-Modus endet nach 4 bis 5 s ohne Nachricht
#define STILL_MS 400                    // so lange nichts vom Display: Eine Antwort fehlt
#define KLEMMT_MS 2000                  // die Leitung nimmt nichts an
#define ENDE_MS 150
#define NOCHMAL_MS (5 * 60 * 1000)      // nach einem Fehler, dann jedes Mal doppelt so lange
#define NOCHMAL_MAX_MS (6 * 3600 * 1000)

typedef enum { RUHE = 0, KENNUNG, WORT, MELDUNG, BAUEN, SENDEN, PRUEFEN, SICHERN, AUFTRAG, WARTEN, ABSCHLUSS, ENDE } stufe_t;
typedef enum { T_KEINER = 0, T_BILD, T_RAHMEN, T_LESEN } tausch_t;

struct nspr {
    n_kern_t *k;
    n_regel_t *r;
    ndp_t *d;
    nspr_anbindung_t a;
    int seiten;                         // in der Datei, 0 = keine oder kaputt
    nspr_merk_t merk;
    int64_t ms;
    // Was gilt und was das Display zeigt
    int sprache;                        // -1 = noch nicht gelesen
    int64_t sprache_ms;                 // seit wann
    int gezeigt;                        // VP 1100, -1 = unbekannt
    uint8_t seite;                      // zuletzt gemeldete Seite
    int64_t nachlesen_ms[2];            // am Display gewählt: dann die Einstellung neu lesen, 0 = nicht
    int64_t am_display_bis;             // bis dahin kommt eine Änderung von dort, VP 1100 stimmt dann schon
    bool satz_anders;
    bool ansehen;                       // Kennung einmal prüfen, auch wenn nichts zu schreiben ist
    int64_t ruhe_ab;
    int fehlschlaege;
    int64_t naechster_ms;
    // Hebel nach Eco (or_kern.c, eco_schlaf): hoch und wieder herunter weckt. Der Roh-Modus löscht das in der Hauptplatine
    uint8_t zustand_alt;
    bool aus_eco, hebel_nachholen, hebel_oben, hebel_war_oben;
    // Mithören: Strom des Werkzeugs, in Rahmen zerlegt
    uint8_t mit[16];
    uint16_t mit_n, mit_soll;
    // Lauf
    stufe_t stufe;
    int ziel, nr;                       // Sprache und Seite, an der er ist
    int geschrieben;
    bool abbruch, misslungen;
    bool jpeg_da;                       // dieser Lauf schreibt Seiten (nicht nur VP 1100)
    bool merk_offen;                    // merk ist anders als gespeichert
    int64_t stufe_ms, gesendet_ms;
    uint8_t *jpeg, *arbeit;
    uint32_t laenge, ort;               // Byte
    int nachbessern;
    bool einzeln;                       // SENDEN bessert nur eine Stelle nach
    int ende_versuch;
    // Austausch mit dem Display
    tausch_t t;
    uint32_t t_ort;                     // T_BILD: Byte im JPEG, T_LESEN: VP
    int t_n, t_i, t_versuch;            // Rahmen, davon hinaus. T_LESEN: Worte
    bool t_leeren;                      // Nullen: Das Display steckt vielleicht mitten in einem Rahmen
    uint8_t t_rahmen[24];
    size_t t_rahmen_n, t_gesehen;
    int64_t t_ms;
    uint8_t rein[600];
    const uint8_t *t_daten;             // Ergebnis von T_LESEN, zeigt in rein
    // Auftrag an nspr_arbeiten()
    struct {
        bool bauen, sichern, fertig, gut, dran;
        int nr, ziel;
        nspr_merk_t merk;
    } arb;
};

static const char *const KUERZEL[NSB_SPRACHEN] = {"it", "en", "de", "fr", "sv"};
static const char *const NAME[NSB_SPRACHEN] = {"Italienisch", "Englisch", "Deutsch", "Französisch", "Schwedisch"};

const char *nspr_kuerzel(int s) { return KUERZEL[s >= 0 && s < NSB_SPRACHEN ? s : NSPR_DEUTSCH]; }

int nspr_sprache(const n_regel_t *r)
{
    const nrg_einst_t *e = r ? n_regel_einst(r, RR_E_SPRACHE) : NULL;
    return e && e->gueltig && e->wert >= 0 && e->wert < NSB_SPRACHEN ? (int)e->wert : -1;
}

const char *nspr_lage_text(nspr_lage_t l)
{
    static const char *const T[] = {"fertig", "wartet", "laeuft", "satz_anders"};
    return T[l <= NSPR_SATZ_ANDERS ? l : 0];
}

// ------------------------------------------------------------------ Was steht im Display?
static nspr_eintrag_t *eintrag(nspr_merk_t *m, uint8_t seite)
{
    for (uint32_t i = 0; i < m->n; i++)
        if (m->e[i].seite == seite) return &m->e[i];
    return NULL;
}

static void merken(nspr_merk_t *m, uint8_t seite, uint8_t sprache, uint32_t crc)
{
    nspr_eintrag_t *e = eintrag(m, seite);
    if (!e) {
        if (m->n >= NSB_SEITEN_MAX) return;
        e = &m->e[m->n++];
    }
    *e = (nspr_eintrag_t){.seite = seite, .sprache = sprache, .crc = crc};
}

static void vergessen(nspr_merk_t *m, uint8_t seite)               // wieder deutsch aus dem Satz
{
    nspr_eintrag_t *e = eintrag(m, seite);
    if (e) *e = m->e[--m->n];
}

static bool stimmt(const nspr_t *s, int nr, int sprache)
{
    const nsb_seite_t b = nsb_seite(s->a.bilder, nr);
    const nspr_eintrag_t *e = eintrag((nspr_merk_t *)&s->merk, b.seite);
    // Nach der CRC, nicht nach der Sprache: Manche Seite sieht in zwei Sprachen gleich aus und bleibt dann stehen
    return e ? e->sprache != NSPR_UNBESTIMMT && e->crc == b.crc[sprache] : b.crc[NSPR_DEUTSCH] == b.crc[sprache];
}

static int naechste(const nspr_t *s, int ab)                        // Seite, die noch fehlt, -1 = keine
{
    if (s->sprache < 0) return -1;
    for (int i = ab; i < s->seiten; i++)
        if (!stimmt(s, i, s->sprache)) return i;
    return -1;
}

static bool wort_fehlt(const nspr_t *s) { return s->sprache >= 0 && s->gezeigt >= 0 && s->gezeigt != s->sprache; }

nspr_lage_t nspr_lage(const nspr_t *s, int *offen)
{
    int n = 0;
    for (int i = 0; s && i < s->seiten && s->sprache >= 0; i++) n += !stimmt(s, i, s->sprache);
    if (offen) *offen = n;
    if (!s) return NSPR_FERTIG;
    if (s->stufe != RUHE) return NSPR_LAEUFT;
    if (wort_fehlt(s)) return NSPR_WARTET;
    return !n ? NSPR_FERTIG : s->satz_anders ? NSPR_SATZ_ANDERS : NSPR_WARTET;
}

// ------------------------------------------------------------------ Rahmen des Displays: 5A A5 Länge Inhalt CRC-16/MODBUS
static uint16_t crc16(const uint8_t *p, size_t n)
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (uint16_t)(c & 1 ? c >> 1 ^ 0xA001 : c >> 1);
    }
    return c;
}

static size_t rahmen(uint8_t *b, uint8_t befehl, uint32_t vp, const uint8_t *d, size_t n)
{
    b[0] = 0x5A;
    b[1] = 0xA5;
    b[2] = (uint8_t)(n + 5);
    b[3] = befehl;
    b[4] = (uint8_t)(vp >> 8);
    b[5] = (uint8_t)vp;
    memcpy(b + 6, d, n);
    const uint16_t c = crc16(b + 3, n + 3);
    b[6 + n] = (uint8_t)c;
    b[7 + n] = (uint8_t)(c >> 8);
    return n + 8;
}

// ------------------------------------------------------------------ Ein Austausch: senden, Antworten zählen, bei Verlust noch einmal
static bool portion(nspr_t *s, int fenster)
{
    s->t_i = 0;
    s->t_gesehen = 0;
    s->t_ms = s->ms;
    return ndp_portion_eigen(s->d, s->rein, sizeof s->rein, fenster) == NDP_OK;
}

static void tausch(nspr_t *s, tausch_t t, uint32_t ort, int n)
{
    s->t = t;
    s->t_ort = ort;
    s->t_n = n;
    s->t_versuch = 0;
    s->t_leeren = false;
    if (!portion(s, t == T_BILD ? FENSTER : 1)) s->abbruch = true;
}

static void tausch_rahmen(nspr_t *s, uint32_t vp, const uint8_t *d, size_t n)
{
    s->t_rahmen_n = rahmen(s->t_rahmen, 0x82, vp, d, n);
    tausch(s, T_RAHMEN, 0, 1);
}

static bool antwort_da(nspr_t *s)                                   // jede Antwort dieser Portion ist gekommen
{
    int ok = 0;
    const size_t n = ndp_gekommen(s->d);
    for (size_t i = 0; i + 5 <= n;) {
        const uint8_t *f = s->rein + i;
        const size_t l = f[2];
        if (f[0] != 0x5A || f[1] != 0xA5 || l < 3 || i + 3 + l > n || crc16(f + 3, l - 2) != (f[1 + l] | f[2 + l] << 8)) {
            i++;
            continue;
        }
        if (l == 5 && f[3] == 0x82 && f[4] == 'O' && f[5] == 'K') ok++;
        if (s->t == T_LESEN && l == 6 + 2 * (size_t)s->t_n && f[3] == 0x83 && (uint32_t)(f[4] << 8 | f[5]) == s->t_ort && f[6] == s->t_n) {
            s->t_daten = f + 7;
            return true;
        }
        i += 3 + l;
    }
    return s->t != T_LESEN && ok == s->t_n;
}

// 0 = läuft, 1 = fertig, -1 = das Display antwortet nicht richtig (oder s->abbruch)
static int tausch_takt(nspr_t *s)
{
    const int alle = s->t_leeren ? 3 : s->t == T_LESEN ? 1 : s->t_n;
    while (s->t_i < alle) {
        uint8_t b[RR_ANZ_ROH_MAX] = {0};
        size_t n;
        if (s->t_leeren) n = s->t_i < 2 ? sizeof b : 260 - 2 * sizeof b;
        else if (s->t == T_LESEN) {
            const uint8_t w = (uint8_t)s->t_n;
            n = rahmen(b, 0x83, s->t_ort, &w, 1);
        } else if (s->t == T_RAHMEN) {
            n = s->t_rahmen_n;
            memcpy(b, s->t_rahmen, n);
        } else {
            uint8_t d[NUTZ] = {0};
            const uint32_t o = s->t_ort + (uint32_t)s->t_i * NUTZ;
            uint32_t m = s->laenge - o < NUTZ ? s->laenge - o : NUTZ;
            memcpy(d, s->jpeg + o, m);
            m += m & 1;
            n = rahmen(b, 0x82, VP_PUFFER + o / 2, d, m);
        }
        if (!ndp_senden(s->d, b, n)) break;
        s->t_i++;
        s->t_ms = s->gesendet_ms = s->ms;
    }
    const bool fertig = ndp_fertig(s->d);
    if (ndp_lage(s->d) != NDP_OK) {
        s->abbruch = true;
        return -1;
    }
    if (ndp_gekommen(s->d) != s->t_gesehen) {
        s->t_gesehen = ndp_gekommen(s->d);
        s->t_ms = s->ms;
        if (!s->t_leeren && s->t_i == alle && antwort_da(s)) return 1;
    }
    if (s->ms - s->t_ms < (s->t_i < alle ? KLEMMT_MS : STILL_MS) || !fertig) return 0;
    if (s->t_i < alle) return -1;
    if (s->t_leeren) {
        s->t_leeren = false;
        if (!portion(s, s->t == T_BILD && s->t_versuch < 2 ? FENSTER : 1)) s->abbruch = true;
        return 0;
    }
    if (++s->t_versuch >= VERSUCHE) return -1;
    s->t_leeren = true;
    if (!portion(s, 1)) s->abbruch = true;
    return 0;
}

// ------------------------------------------------------------------ Rechnen und Speichern (ohne Sperre)
static void arbeit(nspr_t *s, bool bauen, bool sichern)
{
    s->arb.bauen = bauen;
    s->arb.sichern = sichern;
    s->arb.nr = s->nr;
    s->arb.ziel = s->ziel;
    s->arb.merk = s->merk;
    s->arb.gut = false;
    s->arb.fertig = false;
    s->arb.dran = true;
}

bool nspr_arbeiten(nspr_t *s)
{
    if (!s) return false;
    if (s->a.sperren) s->a.sperren(s->a.ctx);
    const bool dran = s->arb.dran && !s->arb.fertig;
    if (s->a.freigeben) s->a.freigeben(s->a.ctx);
    if (!dran) return false;
    // Bis fertig gesetzt ist, fasst nspr_takt() weder arb noch jpeg und arbeit an
    bool gut = !s->arb.sichern || s->a.merk_schreiben(s->a.ctx, &s->arb.merk);
    if (gut && s->arb.bauen) gut = nsb_bauen(s->a.bilder, s->arb.nr, s->arb.ziel, s->arbeit, s->jpeg);
    if (s->a.sperren) s->a.sperren(s->a.ctx);
    s->arb.gut = gut;
    s->arb.fertig = true;
    if (s->a.freigeben) s->a.freigeben(s->a.ctx);
    return true;
}

// ------------------------------------------------------------------ Darf er?
static bool stoerend(uint8_t befehl)                                // Befehle, für die er den Weg frei macht
{
    return befehl != RR_B_ZEIT && befehl != RR_B_ORTSZEIT && befehl != RR_B_ANZEIGE_KALENDER && befehl != RR_B_ANZEIGE_LICHT &&
           befehl != RR_B_ANZEIGE_SCHONER;
}

static bool befehl_wartet(const n_regel_t *r)
{
    for (int i = 0; i < NRG_JOBS; i++) {
        const nrg_job_t *j = &r->job[i];
        if (j->id && j->stand != NRG_J_FERTIG && j->art == NRG_A_BEFEHL && stoerend(j->befehl)) return true;
    }
    return false;
}

static bool maschine_ruht(const nspr_t *s)
{
    const n_regel_t *r = s->r;
    return n_regel_geraet(r) == RR_G_ORIGINALPLATINE && n_regel_bereit(r) && n_regel_verbunden(r) && !r->ohne_senden && r->hallo_da &&
           r->hallo.fw_version >= RR_ANZ_ROH_AB && r->status_da && r->status.zustand == RR_Z_STANDBY && !s->hebel_oben && !befehl_wartet(r);
}

static void stufe(nspr_t *s, stufe_t n)
{
    s->stufe = n;
    s->stufe_ms = s->ms;
}

static void beenden(nspr_t *s, bool misslungen)
{
    s->misslungen |= misslungen;
    s->ende_versuch = 0;
    ndp_portion_ende(s->d);
    stufe(s, ENDE);
}

// ------------------------------------------------------------------ Lauf
static void beginnen(nspr_t *s)
{
    if (!ndp_eigen(s->d, true)) return;
    s->ziel = s->sprache;
    s->nr = -1;
    s->geschrieben = 0;
    s->abbruch = s->misslungen = s->jpeg_da = false;
    s->ansehen = false;
    s->r->befehle_halten = true;
    s->hebel_nachholen |= s->aus_eco;
    stufe(s, KENNUNG);
    tausch(s, T_LESEN, NSB_VP_KENNUNG, 2);
}

static bool speicher(nspr_t *s)
{
    uint32_t max = 0;
    for (int i = 0; i < s->seiten; i++) {
        const uint32_t l = nsb_seite(s->a.bilder, i).laenge[s->ziel];
        if (l > max) max = l;
    }
    s->arbeit = s->a.holen(s->a.ctx, NSB_ARBEIT);
    s->jpeg = s->a.holen(s->a.ctx, max);
    return s->arbeit && s->jpeg;
}

static void kennung_da(nspr_t *s)
{
    const uint32_t da = (uint32_t)s->t_daten[0] << 24 | (uint32_t)s->t_daten[1] << 16 | (uint32_t)s->t_daten[2] << 8 | s->t_daten[3];
    if (da != s->merk.kennung) {
        // Ein anderer Satz: über das Werkzeug (dann hat er mitgehört) oder mit der SD-Karte. Was nicht deutsch war, ist jetzt vielleicht deutsch
        for (uint32_t i = 0; i < s->merk.n; i++) s->merk.e[i].sprache = NSPR_UNBESTIMMT;
        s->merk.kennung = da;
        s->merk_offen = true;
    }
    const bool anders = s->seiten && da != nsb_kennung(s->a.bilder);
    if (anders && !s->satz_anders)
        nk_journal(s->k, "platine", "Großes Display: Der Satz passt nicht zu dieser Firmware. Menü und Wartung folgen der Sprache erst nach dem Display-Update");
    s->satz_anders = anders;
}

static void weiter(nspr_t *s)                                       // nächste Seite oder Schluss, die vorige wird dabei gesichert
{
    const bool sichern = s->nr >= 0;
    s->nr = s->satz_anders ? -1 : naechste(s, s->nr + 1);
    if (s->nr < 0 && !sichern) {
        beenden(s, false);
        return;
    }
    arbeit(s, s->nr >= 0, sichern);
    stufe(s, s->nr >= 0 ? BAUEN : ABSCHLUSS);
}

static void lauf(nspr_t *s)
{
    // Die Maschine wird gebraucht oder jemand wählt noch: sofort aufhören. Ein begonnenes Seitenbild gilt als unbestimmt
    if (s->abbruch || !maschine_ruht(s) || s->sprache != s->ziel) {
        beenden(s, false);
        return;
    }
    const bool rechnet = s->stufe == BAUEN || s->stufe == SICHERN || s->stufe == ABSCHLUSS;
    if (rechnet) {
        if (!s->arb.fertig) {                                       // solange hält ein Leseauftrag den Roh-Modus wach
            if (s->t != T_KEINER) {
                if (tausch_takt(s)) s->t = T_KEINER;
            } else if (s->ms - s->gesendet_ms >= WACH_MS) tausch(s, T_LESEN, VP_SEITE, 1);
            return;
        }
        if (s->t != T_KEINER && !tausch_takt(s)) return;
        s->t = T_KEINER;
        s->arb.dran = false;
        if (!s->arb.gut) {
            beenden(s, true);
            return;
        }
        if (s->stufe == ABSCHLUSS) {
            beenden(s, false);
        } else if (s->stufe == BAUEN) {
            const nsb_seite_t b = nsb_seite(s->a.bilder, s->nr);
            s->laenge = b.laenge[s->ziel];
            s->ort = 0;
            s->nachbessern = 0;
            s->einzeln = false;
            stufe(s, SENDEN);
        } else {
            const uint8_t d[8] = {0x5A, 0x02, VP_PUFFER >> 8, VP_PUFFER & 0xFF, 0, nsb_seite(s->a.bilder, s->nr).seite, 0, 0};
            stufe(s, AUFTRAG);
            tausch_rahmen(s, VP_SEITENBILD, d, sizeof d);
        }
        if (s->stufe != SENDEN) return;
        const uint32_t rest = (s->laenge + NUTZ - 1) / NUTZ;
        tausch(s, T_BILD, 0, rest < PORTION ? (int)rest : PORTION);
        return;
    }

    const int erg = tausch_takt(s);
    if (!erg) return;
    if (erg < 0) {
        beenden(s, true);
        return;
    }
    s->t = T_KEINER;
    switch (s->stufe) {
    case KENNUNG: {
        kennung_da(s);
        const uint8_t d[2] = {0, (uint8_t)s->ziel};
        stufe(s, WORT);
        tausch_rahmen(s, VP_SPRACHE, d, sizeof d);                  // die Meldung steht schon in der neuen Sprache
        break;
    }
    case WORT:
        if (s->satz_anders || naechste(s, 0) < 0) {
            weiter(s);
        } else if (!speicher(s)) {
            beenden(s, true);
        } else {
            const uint8_t d[4] = {0x5A, 0x01, 0, SEITE_UPDATE};
            s->jpeg_da = true;
            stufe(s, MELDUNG);
            tausch_rahmen(s, VP_SEITE, d, sizeof d);
        }
        break;
    case MELDUNG: weiter(s); break;
    case SENDEN: {
        s->ort += (uint32_t)s->t_n * NUTZ;
        if (!s->einzeln && s->ort < s->laenge) {
            const uint32_t rest = (s->laenge - s->ort + NUTZ - 1) / NUTZ;
            tausch(s, T_BILD, s->ort, rest < PORTION ? (int)rest : PORTION);
            break;
        }
        if (!s->einzeln) s->ort = 0;
        else s->ort = s->t_ort / LESEN * LESEN;                     // die nachgebesserte Stelle noch einmal lesen
        stufe(s, PRUEFEN);
        goto lesen;
    }
    case PRUEFEN: {
        const uint32_t n = s->laenge - s->ort < LESEN ? s->laenge - s->ort : LESEN;
        if (memcmp(s->t_daten, s->jpeg + s->ort, n)) {
            // Ein falsches Byte verschöbe im JPEG alles dahinter: diese Stelle neu schreiben, ganze Rahmen darum herum
            if (++s->nachbessern > NACHBESSERN) {
                beenden(s, true);
                break;
            }
            const uint32_t ab = s->ort / NUTZ * NUTZ, bis = s->ort + n;
            s->einzeln = true;
            stufe(s, SENDEN);
            tausch(s, T_BILD, ab, (int)((bis - ab + NUTZ - 1) / NUTZ));
            break;
        }
        s->ort += n;
        if (s->ort < s->laenge) goto lesen;
        // Alles richtig im RAM. Erst merken, dass diese Seite gleich unbestimmt ist, dann der Auftrag
        merken(&s->merk, nsb_seite(s->a.bilder, s->nr).seite, NSPR_UNBESTIMMT, 0);
        arbeit(s, false, true);
        stufe(s, SICHERN);
        break;
    }
    lesen: {
        const uint32_t n = s->laenge - s->ort < LESEN ? s->laenge - s->ort : LESEN;
        tausch(s, T_LESEN, VP_PUFFER + s->ort / 2, (int)((n + 1) / 2));
        break;
    }
    case AUFTRAG:
        stufe(s, WARTEN);
        tausch(s, T_LESEN, VP_SEITENBILD, 1);
        break;
    case WARTEN:
        if (s->t_daten[0] == 0x5A) {                                // das Display packt noch aus
            if (s->ms - s->stufe_ms > AUFTRAG_MS) beenden(s, true);
            else tausch(s, T_LESEN, VP_SEITENBILD, 1);
            break;
        }
        {
            const nsb_seite_t b = nsb_seite(s->a.bilder, s->nr);
            if (b.crc[s->ziel] == b.crc[NSPR_DEUTSCH]) vergessen(&s->merk, b.seite);
            else merken(&s->merk, b.seite, (uint8_t)s->ziel, b.crc[s->ziel]);
        }
        s->geschrieben++;
        weiter(s);
        break;
    default: break;
    }
}

static void schluss(nspr_t *s)                                      // Modus aus, die Hauptplatine beschreibt das Display neu
{
    // Nach fünf Versuchen ohne Quittung ist die Leitung weg, dann endet der Modus dort nach 4 bis 5 s von selbst
    const bool aus = s->ende_versuch && (ndp_beendet(s->d) || s->ende_versuch > 5);
    if (!aus) {
        if (s->ende_versuch && s->ms - s->stufe_ms < ENDE_MS) return;
        // Leitung voll: im nächsten Takt wieder. Geht gar nichts, endet der Modus dort nach 4 bis 5 s von selbst
        if (!ndp_beenden_eigen(s->d) && n_regel_verbunden(s->r) && s->ms - s->stufe_ms < RR_ANZ_ROH_S * 1000) return;
        s->ende_versuch++;
        s->stufe_ms = s->ms;
        return;
    }
    s->r->befehle_halten = false;                                   // Befehle gehen jetzt hinaus, auch wenn nebenher noch gerechnet wird
    if (s->arb.dran && !s->arb.fertig) return;
    s->arb.dran = false;
    ndp_eigen(s->d, false);
    if (s->arbeit) s->a.geben(s->a.ctx, s->arbeit);
    if (s->jpeg) s->a.geben(s->a.ctx, s->jpeg);
    s->arbeit = s->jpeg = NULL;
    s->t = T_KEINER;
    s->ruhe_ab = s->ms;
    stufe(s, RUHE);
    char t[112];
    if (s->misslungen) {
        const int64_t w = (int64_t)NOCHMAL_MS << (s->fehlschlaege < 7 ? s->fehlschlaege : 7);
        s->fehlschlaege++;
        s->naechster_ms = s->ms + (w < NOCHMAL_MAX_MS ? w : NOCHMAL_MAX_MS);
        snprintf(t, sizeof t, "Großes Display: Die Sprache kam nicht ganz an, nächster Versuch von selbst");
    } else if (s->geschrieben && naechste(s, 0) < 0) {
        s->fehlschlaege = 0;
        snprintf(t, sizeof t, "Großes Display: Seiten jetzt auf %s", NAME[s->ziel]);
    } else if (s->jpeg_da) {
        snprintf(t, sizeof t, "Großes Display: Sprache unterbrochen, der Rest folgt im nächsten Standby");
    } else return;
    nk_journal(s->k, "platine", t);
}

// ------------------------------------------------------------------ Mithören
// Das Werkzeug überträgt nur Seiten, die im neuen Satz anders sind. Genau die sind danach deutsch, auch wenn der Lauf später abbricht
static void mitgehoert(void *ctx, const uint8_t *b, size_t n)
{
    nspr_t *s = ctx;
    s->ansehen = true;
    s->satz_anders = false;
    s->ruhe_ab = s->ms;
    for (; n; n--, b++) {
        if (s->mit_n < 2 && *b != (s->mit_n ? 0xA5 : 0x5A)) {
            s->mit_n = *b == 0x5A;
            s->mit[0] = *b;
            continue;
        }
        if (s->mit_n < sizeof s->mit) s->mit[s->mit_n] = *b;
        s->mit_n++;
        if (s->mit_n == 3) s->mit_soll = (uint16_t)(3 + *b);
        if (s->mit_n < 3 || s->mit_n < s->mit_soll) continue;
        const uint8_t *f = s->mit;
        if (s->mit_soll >= 14 && f[3] == 0x82 && f[4] == 0 && f[5] == VP_SEITENBILD && f[6] == 0x5A && f[7] == 0x02 && !f[10]) {
            vergessen(&s->merk, f[11]);
            s->merk_offen = true;
        }
        s->mit_n = 0;
    }
}

static void empfang(void *ctx, uint8_t typ, const uint8_t *nutz, size_t n, int64_t ms)
{
    nspr_t *s = ctx;
    rr_anzeige_t a;
    if (typ != RR_ANZEIGE || !rr_unpack_anzeige(nutz, n, &a)) return;
    s->ruhe_ab = ms;                                                // jemand steht davor, auch im Standby
    if (a.art == RR_ANZ_DA) {
        s->gezeigt = nspr_sprache(s->r);                            // die Hauptplatine hat das Display eben ganz beschrieben
        s->seite = 0;
        return;
    }
    if (a.art != RR_ANZ_SEITE) return;
    if (s->seite == SEITE_SPRACHWAHL && a.seite != SEITE_SPRACHWAHL) {
        // Am Display gewählt: Die Hauptplatine übernimmt es kurz danach und meldet es nicht
        s->am_display_bis = ms + 5000;
        s->nachlesen_ms[0] = ms + 400;
        s->nachlesen_ms[1] = ms + 2000;
    }
    s->seite = a.seite;
}

// ------------------------------------------------------------------ Takt
static void beobachten(nspr_t *s)
{
    n_regel_t *r = s->r;
    for (int i = 0; i < 2; i++)
        if (s->nachlesen_ms[i] && s->ms >= s->nachlesen_ms[i]) {
            s->nachlesen_ms[i] = 0;
            n_regel_nachlesen(r, RR_E_SPRACHE);
        }
    const int jetzt = nspr_sprache(r);
    if (jetzt != s->sprache) {
        if (jetzt >= 0 && s->gezeigt < 0) s->gezeigt = jetzt;       // beim ersten Lesen: So hat die Hauptplatine das Display beschrieben
        if (s->ms < s->am_display_bis) s->gezeigt = jetzt;
        s->sprache = jetzt;
        s->sprache_ms = s->ms;
        s->fehlschlaege = 0;
        s->naechster_ms = 0;
    }
    if (!r->status_da) return;
    const uint8_t z = r->status.zustand;
    s->hebel_oben = r->status.eingaenge >> RR_I_HEBEL & 1u;
    if (z != s->zustand_alt) {
        s->aus_eco = z == RR_Z_STANDBY && s->zustand_alt == RR_Z_ECO;
        s->hebel_nachholen = false;
        s->zustand_alt = z;
    }
    if (s->aus_eco && r->anz_roh_ms) s->hebel_nachholen = true;     // auch wenn das Werkzeug den Roh-Modus hatte
    if (z == RR_Z_STANDBY && s->hebel_nachholen && s->hebel_war_oben && !s->hebel_oben) {
        s->hebel_nachholen = false;
        n_regel_befehl(r, RR_B_EIN, 0, 0);
    }
    s->hebel_war_oben = s->hebel_oben;
    if (!maschine_ruht(s) || (ndp_laeuft(s->d) && s->stufe == RUHE)) s->ruhe_ab = s->ms;
}

void nspr_takt(nspr_t *s, int64_t ms)
{
    if (!s) return;
    s->ms = ms;
    beobachten(s);
    if (s->stufe == ENDE) schluss(s);
    else if (s->stufe != RUHE) lauf(s);
    if (s->stufe != RUHE) return;
    if (s->arb.dran && s->arb.fertig) s->arb.dran = false;
    if (s->merk_offen && !s->arb.dran) {
        s->merk_offen = false;
        arbeit(s, false, true);
    }
    if (s->arb.dran || s->sprache < 0 || !maschine_ruht(s) || !(s->r->status.flags & RR_FL_ANZEIGE) || ms < s->naechster_ms ||
        ms - s->sprache_ms < NSPR_NACH_WAHL_MS || n_kern_belegt(s->k) || n_kern_bootschutz_aktiv(s->k))
        return;
    const bool seiten = (naechste(s, 0) >= 0 && !s->satz_anders) || (s->ansehen && s->seiten && s->merk.n);
    if ((seiten && ms - s->ruhe_ab >= NSPR_RUHE_MS) || (wort_fehlt(s) && !seiten && ms - s->ruhe_ab >= NSPR_NACH_WAHL_MS)) beginnen(s);
}

nspr_t *nspr_neu(n_kern_t *k, n_regel_t *r, ndp_t *d, const nspr_anbindung_t *a)
{
    nspr_t *s = d ? calloc(1, sizeof *s) : NULL;
    if (!s) return NULL;
    s->k = k;
    s->r = r;
    s->d = d;
    s->a = *a;
    s->sprache = s->gezeigt = -1;
    s->ansehen = true;
    if (nsb_pruefen(a->bilder, a->bilder_n)) s->seiten = nsb_anzahl(a->bilder);
    else if (a->bilder) nk_journal(k, "platine", "Großes Display: Die Seitenbilder in der Firmware sind beschädigt");
    if (!a->merk_lesen(a->ctx, &s->merk) || s->merk.form != NSPR_FORM || s->merk.n > NSB_SEITEN_MAX) s->merk = (nspr_merk_t){.form = NSPR_FORM};
    if (!n_regel_zusatz(r, empfang, s)) {
        free(s);
        return NULL;
    }
    ndp_mithoeren(d, mitgehoert, s);
    k->sprache = s;
    return s;
}

void nspr_frei(nspr_t *s)
{
    if (!s) return;
    if (s->k->sprache == s) s->k->sprache = NULL;
    ndp_mithoeren(s->d, NULL, NULL);
    if (s->arbeit) s->a.geben(s->a.ctx, s->arbeit);
    if (s->jpeg) s->a.geben(s->a.ctx, s->jpeg);
    free(s);
}
