// Absichten nach docs/schnittstellen.md §7. C-Übertragung von werkzeuge/simulator/absichten.py
// und dem Aufruf in kern.py (Sicht je Quelle, Ausführung, Bestätigung nur durch Beobachtung).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_intern.h"

static bool setze(char *grund, size_t max, const char *text)
{
    if (grund && max) n_kopieren(grund, max, text);
    return false;
}

// Schritte 1–3 (Quelle, Weg): hängen nur von Vertrag und Quelle ab. Eine Stufen-Sperre gibt es nicht mehr
//: Eine Absicht ist verfügbar, sobald ihr Weg vollständig ist.
bool na_grundsaetzlich(n_kern_t *k, int art, const char *quelle, char *grund, size_t max)
{
    if (grund && max) grund[0] = 0;
    if (art < 0 || art >= RP_A_ANZAHL) return setze(grund, max, "unbekannte Absicht");
    const nv_absicht_t *a = &k->v.absichten[art];
    // 1. Quelle
    if (!nv_quelle_erlaubt(a, quelle)) {
        bool nur_lokal = a->n_quellen == 1 && strcmp(a->quellen[0], "lokal") == 0;
        return setze(grund, max, nur_lokal ? "nur am Gerät" : "nicht für diese Quelle");
    }
    // 2. Weg
    if (!a->weg_vollstaendig) {
        if (a->status && strcmp(a->status, "geplant") == 0) return setze(grund, max, "kommt mit der Box");
        char t[240];
        snprintf(t, sizeof t, "Weg noch unbekannt: %s", a->luecke && a->luecke[0] ? a->luecke : "–");
        return setze(grund, max, t);
    }
    return true;
}

// Ein Standby ist unterwegs, maschine.zustand zeigt noch den alten Stand. „Ein“ direkt danach darf daran nicht scheitern
static bool standby_unterwegs(const n_kern_t *k)
{
    for (int i = 0; i < k->a_n; i++) {
        const na_eintrag_t *e = &k->archiv[(k->a_kopf + i) % NA_ARCHIV];
        if (e->art == RP_A_STANDBY && e->zustand == NA_AUSSTEHEND) return true;
    }
    return false;
}

// Reihenfolge genau wie §7. zustand: maschine.zustand (NULL = None)
bool na_verfuegbarkeit(n_kern_t *k, int art, const char *quelle, const char *zustand, char *grund, size_t max)
{
    if (!na_grundsaetzlich(k, art, quelle, grund, max)) return false;
    const nv_absicht_t *a = &k->v.absichten[art];
    // 3s. Sendefreigabe: ohne sie geht nichts zur Maschine (interne Absichten bleiben)
    if (k->pf.ohne_senden && !a->intern) return setze(grund, max, NA_SENDEN_GRUND);
    // 3a. Sicherer Modus: N bedient die Maschine nur noch so, wie es das Original-Display täte.
    //     Es gelten nur Tasten am Gerät (Quelle lokal), ohne Sollwerte. Web, Matter, Zeitplan und
    //     Automationen (system) sind aus. Beenden (bootschutz_zuruecksetzen) geht immer, auch über web.
    if (k->bs_aktiv && art != RP_A_BOOTSCHUTZ_ZURUECKSETZEN) {
        if (strcmp(quelle, "lokal") != 0) return setze(grund, max, NA_SICHER_GRUND);
        if (art == RP_A_SOLL_KAFFEE || art == RP_A_SOLL_DAMPF) return setze(grund, max, NA_SICHER_SOLLWERT_GRUND);
    }
    // 4. Sperre
    if (k->sperre && art != RP_A_SPERRE) return setze(grund, max, "gesperrt");
    // 5. Zustand (gilt nicht für interne Absichten)
    if (!a->intern) {
        bool z_aus = zustand && strcmp(zustand, "aus") == 0;
        bool z_fehler = zustand && strcmp(zustand, "fehler") == 0;
        if (z_aus && art != RP_A_EIN) return setze(grund, max, "Maschine aus");
        if (z_fehler) return setze(grund, max, "Fehler aktiv");
        if (art == RP_A_EIN) {
            bool ruht = zustand && (strcmp(zustand, "standby") == 0 || strcmp(zustand, "eco") == 0 || z_aus);
            // Nur mit Regelrechner: Dort hält n_regel das EIN bis zum neuen STATUS, per Tastenfolge gibt es das nicht
            // Abgesenkt weckt „Ein“ (sonst ginge das nur mit dem Hebel)
            if (!ruht && !nau_gesenkt(k) && !(k->rg && standby_unterwegs(k))) return setze(grund, max, "läuft schon");
        }
    }
    // 5b. Tastenfolge über die Display-Emulation (Brücke „Eigenes DWIN“): Sollwerte nur so, wie sie belegt sind.
    //     In °F kommen Sollwerte ohne +1000, und bei ausgeschaltetem Dampfkessel
    //     öffnet Taste 1 die Seite 6, auf der die Soll-Tasten nie aufgezeichnet wurden. Gilt nur mit Tastenfolgen-
    //     Sendeweg, nicht für die Ersatzplatine (direkt) und nicht ohne Sendeweg.
    if (k->pf.sendeweg.ausfuehren && !k->pf.sendeweg.direkt && (art == RP_A_SOLL_KAFFEE || art == RP_A_SOLL_DAMPF)) {
        const n_wert_t *einheit = &k->wert[RP_W_MASCHINE_EINHEIT];
        const n_wert_t *dampf = &k->wert[RP_W_KESSEL_DAMPF_AN];
        if (einheit->art == NW_TEXT && strcmp(einheit->t, "F") == 0)
            return setze(grund, max, "bei °F an dieser Maschine noch nicht belegt");
        if (dampf->art == NW_BOOL && !dampf->b)
            return setze(grund, max, "bei ausgeschaltetem Dampfkessel an dieser Maschine noch nicht belegt");
    }
    // 6. Fern-Ein
    if (art == RP_A_EIN && !na_fern_ein_erlaubt(k, quelle, grund, max)) return false;
    if (art == RP_A_FREIGABE && strcmp(nk_regel_text(k, "fern_ein.modus", "frei"), "frei") == 0)
        return setze(grund, max, "nicht nötig: Fern-Ein ist frei");
    return true;
}

// Fern-Ein: jede Quelle außer „lokal“ gilt als Fern-Ein (auch web, matter, system und künftige Quellen).
// Ein unbekannter Modus sperrt, damit ein Tippfehler nie freischaltet. Gilt auch für die Befehle der
// Ersatzplatine, die Heizung, Pumpe oder Ausgänge starten (n_regel_api.c).
bool na_fern_ein_erlaubt(n_kern_t *k, const char *quelle, char *grund, size_t max)
{
    if (strcmp(quelle, "lokal") == 0) return true;
    const char *modus = nk_regel_text(k, "fern_ein.modus", "frei");
    if (strcmp(modus, "A") == 0) {
        const n_wert_t *fg = &k->wert[RP_W_BOX_FREIGABE];
        if (!(fg->art == NW_TEXT && strcmp(fg->t, "scharf") == 0))
            return setze(grund, max, "Fern-Ein nicht freigegeben (am Gerät freigeben)");
    } else if (strcmp(modus, "frei") != 0) {
        return setze(grund, max, "Fern-Ein abgeschaltet");
    }
    return true;
}

// Welche Werte die Maschine gerade annimmt. false: Die Absicht hat keinen Bereich. Die Grenzen kommen aus der Antwort der
// Hauptplatine, nicht aus rr_einst.h: Eine ältere Software darauf kann engere haben als dieser ESP kennt.
bool na_bereich(const n_kern_t *k, int art, double *lo, double *hi)
{
    if (art < 0 || art >= RP_A_ANZAHL || !k->v.absichten[art].hat_bereich) return false;
    const nv_absicht_t *a = &k->v.absichten[art];
    if (!k->rg) {
        *lo = a->tasten_lo;
        *hi = a->tasten_hi;
        return true;
    }
    *lo = a->lo;
    *hi = a->hi;
    const nrg_einst_t *e = art == RP_A_SOLL_KAFFEE  ? n_regel_einst(k->rg, RR_E_SOLL_KAFFEE)
                           : art == RP_A_SOLL_DAMPF ? n_regel_einst(k->rg, RR_E_SOLL_DAMPF)
                                                    : NULL;
    if (e) {
        const double min = ceil(e->min / 100.0), max = floor(e->max / 100.0);
        if (min <= *hi && max >= *lo) {
            *lo = fmax(*lo, min);
            *hi = fmin(*hi, max);
        }
    }
    return true;
}

// Schritt 7b: Der Wert passt zum Vertrag, aber nimmt ihn die Maschine auch an?
bool na_grenze_pruefen(const n_kern_t *k, int art, const n_wert_t *w, char *grund, size_t max)
{
    double lo, hi;
    if (w->art != NW_ZAHL || !na_bereich(k, art, &lo, &hi) || (lo <= w->z && w->z <= hi)) return true;
    char t[96];
    snprintf(t, sizeof t, "%s nimmt %.0f bis %.0f %s an", k->rg ? "Die Hauptplatine" : "Rockets Software", lo, hi, k->v.absichten[art].einheit);
    return setze(grund, max, t);
}

// Schritt 7: Wert prüfen. fehlt = Schlüssel „wert“ nicht im Körper (Python: None)
bool na_wert_pruefen(const nv_absicht_t *a, const n_wert_t *w, bool fehlt, char *grund, size_t max)
{
    (void)fehlt;
    const char *typ = a->wert_typ;
    if (!typ) return true;
    if (strcmp(typ, "bool") == 0) {
        return w->art == NW_BOOL ? true : setze(grund, max, "Wert muss true oder false sein");
    }
    if (strcmp(typ, "int") == 0) {
        if (w->art != NW_ZAHL || w->z != floor(w->z)) return setze(grund, max, "Wert muss eine ganze Zahl sein");
        if (a->hat_bereich && !(a->lo <= w->z && w->z <= a->hi)) {
            char t[96], lo[24], hi[24];
            n_zahl_text(lo, sizeof lo, a->lo);
            n_zahl_text(hi, sizeof hi, a->hi);
            if (a->einheit) snprintf(t, sizeof t, "Wert außerhalb %s…%s %s", lo, hi, a->einheit);
            else snprintf(t, sizeof t, "Wert außerhalb %s…%s", lo, hi);
            return setze(grund, max, t);
        }
        return true;
    }
    if (strcmp(typ, "enum") == 0) {
        if (w->art == NW_TEXT)
            for (int i = 0; i < a->n_werte; i++)
                if (strcmp(a->werte[i], w->t) == 0) return true;
        char t[160] = "Wert muss einer von ";
        for (int i = 0; i < a->n_werte; i++) {
            if (i) strncat(t, ", ", sizeof t - strlen(t) - 1);
            strncat(t, a->werte[i], sizeof t - strlen(t) - 1);
        }
        strncat(t, " sein", sizeof t - strlen(t) - 1);
        return setze(grund, max, t);
    }
    if (strcmp(typ, "datetime") == 0) {
        if (w->art == NW_NULL) return true;
        int64_t ms;
        char puffer[N_TEXT_MAX + 32];
        // Python: datetime.fromisoformat(str(wert)); str(True) = "True" usw.
        if (w->art == NW_TEXT) n_kopieren(puffer, sizeof puffer, w->t);
        else if (w->art == NW_BOOL) n_kopieren(puffer, sizeof puffer, w->b ? "True" : "False");
        else n_zahl_text(puffer, sizeof puffer, w->z);
        if (nz_iso_lesen(puffer, &ms)) return true;
        return setze(grund, max, "Wert muss Datum und Uhrzeit sein (JJJJ-MM-TTTHH:MM)");
    }
    return true;
}

// ------------------------------------------------------------------ Lebenslauf
static void wert_text(const n_wert_t *w, char *aus, size_t max)
{
    if (w->art == NW_NULL) n_kopieren(aus, max, "–");
    else if (w->art == NW_BOOL) n_kopieren(aus, max, w->b ? "an" : "aus");
    else if (w->art == NW_ZAHL) n_zahl_text(aus, max, w->z);
    else n_kopieren(aus, max, w->t);
}

static const char *zustand_text(uint8_t z)
{
    return z == NA_ERLEDIGT ? "erledigt" : z == NA_GESCHEITERT ? "gescheitert" : "ausstehend";
}

void na_eintrag_json(const n_kern_t *k, const na_eintrag_t *e, n_json_t *j)
{
    nj_obj(j);
    nj_ki(j, "id", e->id);
    nj_ks(j, "art", k->v.absichten[e->art].art);
    nj_key(j, "wert");
    switch (e->wert.art) {
    case NW_BOOL: nj_bool(j, e->wert.b); break;
    case NW_ZAHL: nj_zahl(j, e->wert.z); break;
    case NW_TEXT: nj_str(j, e->wert.t); break;
    default: nj_null(j);
    }
    nj_ks(j, "quelle", e->quelle);
    nj_ks(j, "zustand", zustand_text(e->zustand));
    nj_ki(j, "seit_ms", e->seit_ms);
    nj_ki(j, "frist_ms", e->frist_ms);
    nj_ks(j, "grund", e->grund[0] ? e->grund : NULL);
    nj_obj_ende(j);
}

static void melden(n_kern_t *k, const na_eintrag_t *e)
{
    n_json_t j;
    nj_init(&j, 256);
    na_eintrag_json(k, e, &j);
    nk_ereignis(k, "absicht", j.p);
    nj_frei(&j);
    k->letzter_push_ms = INT64_MIN;  // wie kern.py: Signatur löschen, Zustand sofort schicken
}

static void ende(n_kern_t *k, na_eintrag_t *e, int64_t ms, uint8_t zustand, const char *grund)
{
    // Ersetzt, gescheitert oder gesperrt, während die Tastenfolge noch läuft: sofort abbrechen, damit keine weitere
    // Taste zur Maschine geht. Erledigt: die Folge darf zu Ende laufen (nur noch der Rückweg ins Menü, Taste 47).
    if (e->folge && zustand != NA_ERLEDIGT && k->pf.sendeweg.abbrechen)
        k->pf.sendeweg.abbrechen(k->pf.sendeweg.ctx, e->id);
    e->folge = false;
    e->zustand = zustand;
    n_kopieren(e->grund, sizeof e->grund, grund);
    e->ende_ms = ms;
    if (zustand == NA_GESCHEITERT && strcmp(e->quelle, "matter") == 0 && strcmp(grund, "ersetzt") != 0) k->matter_gescheitert++;
    char w[N_TEXT_MAX], text[400];
    wert_text(&e->wert, w, sizeof w);
    if (grund && grund[0])
        snprintf(text, sizeof text, "Absicht %s (%s) von %s: %s: %s", k->v.absichten[e->art].label, w, e->quelle,
                 zustand_text(zustand), grund);
    else
        snprintf(text, sizeof text, "Absicht %s (%s) von %s: %s", k->v.absichten[e->art].label, w, e->quelle,
                 zustand_text(zustand));
    nk_journal(k, "absicht", text);
    melden(k, e);
}

static na_eintrag_t *archiv_nr(n_kern_t *k, int i)  // 0 = ältester
{
    return &k->archiv[(k->a_kopf + i) % NA_ARCHIV];
}

// Tastenfolge der Absicht aus dem Vertrag (weg): feste Schritte, „wiederholen: differenz“ (|Soll − Ist| / schritt
// Tastendrücke, plus oder minus je nach Richtung), „kippen“ (nur wenn Ist ≠ Soll). Rückgabe: Schritte (0 = der Zielwert
// steht schon) oder -1 = geht nicht (Ist unbekannt, Folge zu lang, Taste unbekannt).
// Seitenfolge, die das Original-Display selbst geht (v->seitenwechsel), von „von“ nach „ziel“: Tiefensuche mit
// wachsender Tiefe (höchstens 4 Wechsel), erste Lösung in der Reihenfolge der Liste. Schreibt die Seiten NACH „von“ in
// pfad. Rückgabe: Anzahl (0 = schon dort), -1 = kein Weg.
static bool seitenweg_rek(const n_vertrag_t *v, int cur, int ziel, int tiefe, uint16_t *pfad, int n)
{
    if (tiefe == 0) return cur == ziel;
    for (int i = 0; i < v->n_seitenwechsel; i++) {
        if (v->seitenwechsel[i].von != cur) continue;
        pfad[n] = (uint16_t)v->seitenwechsel[i].nach;
        if (seitenweg_rek(v, v->seitenwechsel[i].nach, ziel, tiefe - 1, pfad, n + 1)) return true;
    }
    return false;
}

static int seitenweg(const n_vertrag_t *v, int von, int ziel, uint16_t *pfad)
{
    if (von == ziel) return 0;
    for (int tiefe = 1; tiefe <= 4; tiefe++)
        if (seitenweg_rek(v, von, ziel, tiefe, pfad, 0)) return tiefe;
    return -1;
}

int na_weg_bauen(const n_kern_t *k, const nv_absicht_t *a, const n_wert_t *wert, n_weg_t *w)
{
    w->n = 0;
    if (!a->weg_vollstaendig || a->weg_schritte == 0) return -1;
    double diff = 0;
    if (a->kippen || a->wiederholt) {
        if (a->n_ziel < 1) return -1;
        const n_wert_t *ist = &k->wert[a->ziel_wert[0]];
        if (a->kippen) {
            if (ist->art != NW_BOOL || wert->art != NW_BOOL) return -1;
            if (ist->b == wert->b) return 0;
        }
        if (a->wiederholt) {
            if (ist->art != NW_ZAHL || wert->art != NW_ZAHL || a->schritt <= 0) return -1;
            diff = round((wert->z - ist->z) / a->schritt);
            if (fabs(diff) > N_WEG_MAX) return -1;
            if (diff == 0) return 0;
        }
    }
    // Steht das Display auf einer anderen Seite als der ersten des Wegs, meldet N die Seitenwechsel, die das Display
    // selbst macht (Taste 0 = Seitenmeldung). Ohne bekannte Seite oder ohne Weg dorthin: nichts voranstellen, der
    // Durchreicher prüft die Seite vor jeder Taste und bricht sonst ab.
    {
        const n_wert_t *cur = &k->wert[RP_W_MASCHINE_SEITE];
        if (cur->art == NW_ZAHL && a->weg_seite[0] >= 0) {
            uint16_t pfad[4];
            const int n = seitenweg(&k->v, (int)cur->z, a->weg_seite[0], pfad);
            for (int i = 0; i < n && w->n < N_WEG_MAX; i++) {
                w->s[w->n].taste = 0;
                w->s[w->n].seite = pfad[i];
                w->n++;
            }
        }
    }
    for (int i = 0; i < a->weg_schritte; i++) {
        if (a->weg_taste[i] < 0 || a->weg_seite[i] < 0) return -1;
        int mal = 1, taste = a->weg_taste[i];
        if (a->weg_wdh[i]) {
            mal = (int)fabs(diff);
            if (diff < 0) {
                if (a->weg_minus[i] < 0) return -1;
                taste = a->weg_minus[i];
            }
        }
        for (int m = 0; m < mal; m++) {
            if (w->n >= N_WEG_MAX) return -1;
            w->s[w->n].taste = (uint16_t)taste;
            w->s[w->n].seite = (uint16_t)a->weg_seite[i];
            w->n++;
        }
    }
    return w->n;
}

static void ausfuehren(n_kern_t *k, na_eintrag_t *e)
{
    const nv_absicht_t *a = &k->v.absichten[e->art];
    if (a->intern) {
        switch (e->art) {
        case RP_A_SPERRE:
            k->sperre = e->wert.art == NW_BOOL ? e->wert.b : (e->wert.art == NW_ZAHL ? e->wert.z != 0 : false);
            // Sperre ein: Absichten mit laufender Tastenfolge enden, die Folge bricht ab (ende). Ohne Folge bleibt es
            // wie im Simulator (die Absicht wartet auf ihren Zielwert bzw. die Frist).
            for (int i = 0; k->sperre && i < k->a_n; i++) {
                na_eintrag_t *x = archiv_nr(k, i);
                if (x != e && x->zustand == NA_AUSSTEHEND && x->folge)
                    ende(k, x, k->ms, NA_GESCHEITERT, "gesperrt");
            }
            break;
        case RP_A_ZEITPLAN_AKTIV:
            k->plaene_aktiv = e->wert.art == NW_BOOL ? e->wert.b : (e->wert.art == NW_ZAHL ? e->wert.z != 0 : false);
            break;
        case RP_A_ABWESEND_BIS:
            if (e->wert.art == NW_TEXT && e->wert.t[0]) n_kopieren(k->abwesend_bis, sizeof k->abwesend_bis, e->wert.t);
            else k->abwesend_bis[0] = 0;
            break;
        case RP_A_WARTUNG_ERLEDIGT:
            nau_wartung_erledigt(k, e->wert.art == NW_TEXT ? e->wert.t : "", k->ms, e->quelle);
            break;
        case RP_A_BOOTSCHUTZ_ZURUECKSETZEN:
            nau_bootschutz_zuruecksetzen(k, e->quelle);
            break;
        default:  // freigabe: gehört zur Box, die es ohne Box nicht gibt
            break;
        }
        // Nicht gleich ins Flash: der Takt schreibt spätestens 3 s nach der ersten Änderung (n_kern_schritt)
        if (k->einst_offen_ms == N_KEINE) k->einst_offen_ms = k->ms;
        return;
    }
    // Tastenfolge: nur über den Sendeweg der Plattform. Ohne ihn scheitert die Absicht an der Frist.
    if (k->pf.sendeweg.ausfuehren) {
        static n_sendeauftrag_t auftrag;   // groß (Tastenfolge): nicht auf den Stapel, nur unter der Kern-Sperre benutzt
        memset(&auftrag, 0, sizeof auftrag);
        if (!k->pf.sendeweg.direkt) {
            const int schritte = na_weg_bauen(k, a, &e->wert, &auftrag.weg);
            if (schritte < 0) {
                nk_journal(k, "absicht", "Tastenfolge nicht berechenbar (Istwert unbekannt oder Weg unvollständig)");
                return;
            }
            if (schritte == 0) return;   // Zielwert steht schon: die Beobachtung bestätigt
        }
        auftrag.id = e->id;
        auftrag.absicht = e->art;
        auftrag.art = a->art;
        auftrag.quelle = e->quelle;
        auftrag.hat_wert = e->wert.art == NW_BOOL || e->wert.art == NW_ZAHL;
        auftrag.wert = e->wert.art == NW_BOOL ? (e->wert.b ? 1 : 0) : e->wert.z;
        auftrag.frist_ms = e->frist_ms;
        auftrag.ms = e->seit_ms;
        if (k->pf.sendeweg.ausfuehren(k->pf.sendeweg.ctx, &auftrag)) {
            e->folge = !k->pf.sendeweg.direkt;
        } else {
            const char *g = k->pf.sendeweg.grund ? k->pf.sendeweg.grund(k->pf.sendeweg.ctx) : NULL;
            if (g && g[0]) ende(k, e, e->seit_ms, NA_GESCHEITERT, g);   // sofort, mit dem Grund des Sendewegs
            else nk_journal(k, "absicht", "Sendeweg lehnt die Ausführung ab");
        }
    }
}

bool na_scheitern(n_kern_t *k, uint16_t id, const char *grund)
{
    for (int i = 0; i < k->a_n; i++) {
        na_eintrag_t *e = archiv_nr(k, i);
        if (e->id != id || e->zustand != NA_AUSSTEHEND) continue;
        ende(k, e, k->ms, NA_GESCHEITERT, grund && grund[0] ? grund : "Tastenfolge abgebrochen");
        return true;
    }
    return false;
}

bool n_kern_absicht_scheitern(n_kern_t *k, uint16_t id, const char *grund)
{
    const bool war_offen = na_scheitern(k, id, grund);
    if (war_offen) nk_neu_bauen(k);
    return war_offen;
}

void na_alle_scheitern(n_kern_t *k, const char *grund)
{
    for (int i = 0; i < k->a_n; i++) {
        na_eintrag_t *e = archiv_nr(k, i);
        if (e->zustand == NA_AUSSTEHEND) ende(k, e, k->ms, NA_GESCHEITERT, grund);
    }
}

na_eintrag_t *na_neu(n_kern_t *k, int64_t ms, int art, const n_wert_t *wert, const char *quelle)
{
    if (!k->archiv) return NULL;
    const nv_absicht_t *a = &k->v.absichten[art];
    int64_t frist = art == RP_A_EIN ? 30000 : (a->wiederholt ? 45000 : 10000);   // jede Taste braucht ≈ 1 s
    for (int i = 0; i < k->a_n; i++) {
        na_eintrag_t *alt = archiv_nr(k, i);
        if (alt->art == art && alt->zustand == NA_AUSSTEHEND) ende(k, alt, ms, NA_GESCHEITERT, "ersetzt");
    }
    // „Ein“ gleich nach Standby (Ausnahme in na_verfuegbarkeit): Das Standby wird nie mehr beobachtet, sonst meldete es
    // nach 10 s „keine Bestätigung von der Maschine“
    for (int i = 0; art == RP_A_EIN && k->rg && i < k->a_n; i++) {
        na_eintrag_t *alt = archiv_nr(k, i);
        if (alt->art == RP_A_STANDBY && alt->zustand == NA_AUSSTEHEND) ende(k, alt, ms, NA_ERLEDIGT, NULL);
    }
    uint16_t pos = (uint16_t)((k->a_kopf + k->a_n) % NA_ARCHIV);
    if (k->a_n < NA_ARCHIV) k->a_n++;
    else k->a_kopf = (uint16_t)((k->a_kopf + 1) % NA_ARCHIV);
    na_eintrag_t *e = &k->archiv[pos];
    memset(e, 0, sizeof *e);
    e->id = k->naechste_id;
    e->art = (uint8_t)art;
    e->wert = *wert;
    n_kopieren(e->quelle, sizeof e->quelle, quelle);
    e->zustand = NA_AUSSTEHEND;
    e->seit_ms = ms;
    e->frist_ms = ms + frist;
    e->ende_ms = N_KEINE;
    k->naechste_id = (uint16_t)(k->naechste_id % 65535 + 1);
    char w[N_TEXT_MAX], text[400];
    wert_text(wert, w, sizeof w);
    snprintf(text, sizeof text, "Absicht %s (%s) von %s: ausstehend", a->label, w, quelle);
    nk_journal(k, "absicht", text);
    melden(k, e);
    ausfuehren(k, e);
    if (a->intern) ende(k, e, ms, NA_ERLEDIGT, NULL);
    return e;
}

static bool passt(const n_wert_t *ist, const n_wert_t *soll)
{
    if (ist->art == NW_NULL) return false;
    if (ist->art == NW_BOOL || soll->art == NW_BOOL) return nw_gleich(ist, soll);
    if (ist->art == NW_ZAHL && soll->art == NW_ZAHL) return fabs(ist->z - soll->z) < 0.01;
    return nw_gleich(ist, soll);
}

// Bestätigung nur durch Beobachtung des Zielwerts; Frist 10 s bzw. 30 s
void na_pruefen(n_kern_t *k, int64_t ms)
{
    for (int i = 0; i < k->a_n; i++) {
        na_eintrag_t *e = archiv_nr(k, i);
        if (e->zustand != NA_AUSSTEHEND) continue;
        const nv_absicht_t *a = &k->v.absichten[e->art];
        bool alle = a->n_ziel > 0;
        for (int z = 0; z < a->n_ziel && alle; z++) {
            n_wert_t soll = a->ziel_ist_wert[z] ? e->wert : nl_wert(&a->ziel_soll[z]);
            if (!passt(&k->wert[a->ziel_wert[z]], &soll)) alle = false;
        }
        if (alle) {
            ende(k, e, ms, NA_ERLEDIGT, NULL);
        } else if (ms > e->frist_ms) {
            char t[96];
            snprintf(t, sizeof t, "keine Bestätigung von der Maschine in %d s", (int)((e->frist_ms - e->seit_ms) / 1000));
            ende(k, e, ms, NA_GESCHEITERT, t);
        }
    }
}

void na_laufend_json(n_kern_t *k, int64_t ms, n_json_t *j)
{
    nj_arr(j);
    for (int i = 0; i < k->a_n; i++) {
        na_eintrag_t *e = archiv_nr(k, i);
        int64_t bezug = e->ende_ms != N_KEINE ? e->ende_ms : e->seit_ms;
        if (e->zustand == NA_AUSSTEHEND || ms - bezug <= LAUFEND_FENSTER_MS) na_eintrag_json(k, e, j);
    }
    nj_arr_ende(j);
}

const na_eintrag_t *na_finden(const n_kern_t *k, long id)
{
    for (int i = k->a_n - 1; i >= 0; i--) {
        const na_eintrag_t *e = &k->archiv[(k->a_kopf + i) % NA_ARCHIV];
        if (e->id == id) return e;
    }
    return NULL;
}

// zustand.absichten: je Absicht verfügbar, Grund, Quellen (und „aktuell“ bei internen)
void na_sicht_json(n_kern_t *k, const char *quelle, n_json_t *j)
{
    const char *zustand = nk_zustand_text(k);
    nj_obj(j);
    for (int i = 0; i < RP_A_ANZAHL; i++) {
        const nv_absicht_t *a = &k->v.absichten[i];
        char grund[240];
        bool ok = na_verfuegbarkeit(k, i, quelle, zustand, grund, sizeof grund);
        nj_key(j, a->art);
        nj_obj(j);
        nj_kb(j, "verfuegbar", ok);
        nj_ks(j, "grund", ok ? NULL : grund);
        nj_key(j, "quellen");
        nj_arr(j);
        for (int q = 0; q < a->n_quellen; q++) nj_str(j, a->quellen[q]);
        nj_arr_ende(j);
        double lo, hi;
        if (na_bereich(k, i, &lo, &hi)) {   // was die Maschine jetzt annimmt, für Regler und Tasten der App
            nj_key(j, "bereich");
            nj_arr(j);
            nj_zahl(j, lo);
            nj_zahl(j, hi);
            nj_arr_ende(j);
        }
        if (i == RP_A_SPERRE) {
            nj_kb(j, "aktuell", k->sperre);
        } else if (i == RP_A_ZEITPLAN_AKTIV) {
            nj_kb(j, "aktuell", k->plaene_aktiv);
        } else if (i == RP_A_ABWESEND_BIS) {
            nj_ks(j, "aktuell", k->abwesend_bis[0] ? k->abwesend_bis : NULL);
        } else if (i == RP_A_FREIGABE) {
            nj_key(j, "aktuell");
            nk_wert_json(k, j, &k->wert[RP_W_BOX_FREIGABE], RP_W_BOX_FREIGABE);
        }
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
}
