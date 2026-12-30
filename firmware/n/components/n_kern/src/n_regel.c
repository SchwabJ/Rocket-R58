// Verbindung von N zum Regelrechner, plattformneutral. Siehe include/n_regel.h.
#include "n_regel.h"

#include <string.h>

// ------------------------------------------------------------------ Senden
static void senden(n_regel_t *r, uint8_t typ, uint8_t folge, const uint8_t *nutz, size_t n)
{
    uint8_t buf[RR_LEITUNG_MAX];
    size_t l = rr_rahmen_bauen(typ, folge, nutz, n, buf);
    if (l && r->senden) r->senden(r->ctx, buf, l);
    r->gesendet_ms = r->jetzt_ms;
    const int64_t jetzt_us = r->jetzt_ms * 1000;
    if (r->leitung_frei_us < jetzt_us) r->leitung_frei_us = jetzt_us;
    r->leitung_frei_us += (int64_t)l * 87;   // 10 Bit je Byte bei 115200 Baud
}

static uint8_t neue_folge(n_regel_t *r)
{
    return ++r->folge;
}

static void hallo_senden(n_regel_t *r)
{
    uint8_t n[8];
    size_t l = rr_pack_hallo(r->s3_version, n);
    r->hallo_folge = neue_folge(r);
    r->hallo_ms = r->jetzt_ms;
    r->hallos++;
    if (r->hallos_offen < 255) r->hallos_offen++;
    senden(r, RR_HALLO, r->hallo_folge, n, l);
}

static void job_senden(n_regel_t *r, nrg_job_t *j)
{
    uint8_t n[16];
    size_t l;
    // Zustand vor dem Senden setzen: ein Rückruf darf die Antwort schon während des Sendens hereinreichen (Tests)
    j->stand = NRG_J_GESENDET;
    j->versuche++;
    j->gesendet_ms = r->jetzt_ms;
    if (j->art == NRG_A_BEFEHL) {
        l = rr_pack_befehl(j->befehl, j->arg, n);
        senden(r, RR_BEFEHL, j->folge, n, l);
    } else {
        l = rr_pack_einst_schreiben(j->schluessel, j->arg, n);
        senden(r, RR_EINST_SCHREIBEN, j->folge, n, l);
    }
}

static void lesen_senden(n_regel_t *r)
{
    uint8_t n[8];
    size_t l = rr_pack_einst_lesen(r->lese_index, n);
    r->lese_offen = true;
    r->lese_versuche++;
    r->lese_ms = r->jetzt_ms;
    senden(r, RR_EINST_LESEN, neue_folge(r), n, l);
}

static bool im_lader(const n_regel_t *r)
{
    return r->lader_da && r->jetzt_ms - r->lader_ms <= NRG_LADER_MS;
}

// ------------------------------------------------------------------ Aufträge
static nrg_job_t *job_im_flug(n_regel_t *r)
{
    for (int i = 0; i < NRG_JOBS; i++)
        if (r->job[i].id && r->job[i].stand == NRG_J_GESENDET) return &r->job[i];
    return NULL;
}

// Vorbrühwerte mitten im Bezug stoppten die Pumpe, die Shot-Zeit begänne neu: Sie warten auf das Bezugsende. Die
// eine Stelle dafür, App, Display und Rezepte schreiben alle über die Aufträge hier
static bool haelt_zurueck(const n_regel_t *r, const nrg_job_t *j)
{
    return j->art == NRG_A_EINST_SCHREIBEN && j->schluessel >= RR_E_VORBRUEHEN_AN && j->schluessel <= RR_E_VORBRUEHEN_PAUSE &&
           r->status_da && r->status.zustand == RR_Z_BEZUG && n_regel_verbunden(r);
}

bool n_regel_job_nach_bezug(const n_regel_t *r, const nrg_job_t *j) { return j->stand != NRG_J_FERTIG && haelt_zurueck(r, j); }

// EIN direkt nach STANDBY bei Hebel oben: Der Chip soll den Hebel erst im Standby gesehen haben, belegt durch den
// nächsten STATUS. Nach der Frist geht EIN in jedem Fall hinaus
static bool ein_zu_frueh(const n_regel_t *r, const nrg_job_t *j)
{
    return j->art == NRG_A_BEFEHL && j->befehl == RR_B_EIN && r->standby_offen && (r->status.eingaenge & 1u << RR_I_HEBEL) &&
           r->status_n == r->standby_status_n && r->jetzt_ms - r->standby_ms < NRG_EIN_FRIST_MS;
}

// n_sprache.c hat den Roh-Modus: Der Chip lehnte jeden Befehl ab, er geht gleich nach dem Ende hinaus. Endet der Modus ohne Abmeldung,
// gilt das Halten nicht weiter
static bool roh_haelt(const n_regel_t *r, const nrg_job_t *j)
{
    return j->art == NRG_A_BEFEHL && r->befehle_halten && r->anz_roh_ms && r->jetzt_ms - r->anz_roh_ms < RR_ANZ_ROH_S * 1000;
}

static nrg_job_t *job_naechster(n_regel_t *r)
{
    nrg_job_t *b = NULL;
    for (int i = 0; i < NRG_JOBS; i++)
        if (r->job[i].id && r->job[i].stand == NRG_J_WARTET && !haelt_zurueck(r, &r->job[i]) && !roh_haelt(r, &r->job[i]) &&
            (!b || r->job[i].id < b->id))
            b = &r->job[i];
    return b && ein_zu_frueh(r, b) ? NULL : b;   // NULL statt überholen: die Reihenfolge der Befehle bleibt
}

static void job_fertig(n_regel_t *r, nrg_job_t *j, uint8_t ergebnis)
{
    j->stand = NRG_J_FERTIG;
    j->ergebnis = ergebnis;
    if (j->art == NRG_A_BEFEHL && j->befehl == RR_B_STANDBY && ergebnis == RR_OK) {
        r->standby_offen = true;
        r->standby_status_n = r->status_n;
        r->standby_ms = r->jetzt_ms;
    }
}

static nrg_job_t *job_neu(n_regel_t *r, uint8_t art)
{
    if (r->ohne_senden) return NULL;
    nrg_job_t *p = NULL;
    for (int i = 0; i < NRG_JOBS; i++) {
        nrg_job_t *j = &r->job[i];
        if (!j->id) {
            p = j;
            break;
        }
        if (j->stand == NRG_J_FERTIG && (!p || j->id < p->id)) p = j;   // ältestes fertiges verdrängen
    }
    if (!p) return NULL;
    memset(p, 0, sizeof *p);
    r->naechste_job++;
    if (!r->naechste_job) r->naechste_job = 1;
    p->id = r->naechste_job;
    p->stand = NRG_J_WARTET;
    p->art = art;
    if (r->flash_ruhe) job_fertig(r, p, NRG_E_ZEIT);
    else if (im_lader(r)) job_fertig(r, p, NRG_E_LADER);
    return p;
}

uint32_t n_regel_befehl(n_regel_t *r, uint8_t befehl, int32_t arg, uint32_t absicht)
{
    nrg_job_t *j = job_neu(r, NRG_A_BEFEHL);
    if (!j) return 0;
    j->befehl = befehl;
    j->arg = arg;
    j->absicht = absicht;
    return j->id;
}

static uint32_t einst_auftrag(n_regel_t *r, uint16_t schluessel, int32_t wert, uint32_t absicht)
{
    if (!rr_einst_info(schluessel)) return 0;
    // Zurückgehalten: Es zählt nur der zuletzt gewünschte Wert, der wartende Auftrag bekommt ihn (die Schlange bleibt frei)
    nrg_job_t *wartet = NULL;
    for (int i = 0; i < NRG_JOBS; i++) {
        nrg_job_t *x = &r->job[i];
        if (x->id && x->stand == NRG_J_WARTET && x->schluessel == schluessel && haelt_zurueck(r, x) && (!wartet || x->id > wartet->id))
            wartet = x;
    }
    if (wartet && !r->ohne_senden) {
        wartet->arg = wert;
        wartet->absicht = absicht;
        return wartet->id;
    }
    nrg_job_t *j = job_neu(r, NRG_A_EINST_SCHREIBEN);
    if (!j) return 0;
    j->schluessel = schluessel;
    j->arg = wert;
    j->absicht = absicht;
    return j->id;
}

uint32_t n_regel_einst_schreiben(n_regel_t *r, uint16_t schluessel, int32_t wert, uint32_t absicht)
{
    if (schluessel != RR_E_VORBRUEHEN_AN || !r->vorbr.an) return einst_auftrag(r, schluessel, wert, absicht);
    // Nur der Wunsch ändert sich, der Auftrag ist damit erledigt
    nrg_job_t *j = job_neu(r, NRG_A_EINST_SCHREIBEN);
    if (!j) return 0;
    nrg_einst_t *e = &r->einst[schluessel];
    const rr_einst_info_t *info = rr_einst_info(schluessel);
    j->schluessel = schluessel;
    j->arg = wert;
    j->absicht = absicht;
    j->min = info->min;
    j->max = info->max;
    if (j->stand == NRG_J_FERTIG) return j->id;   // Update oder Lader
    const bool passt = wert >= info->min && wert <= info->max;
    if (passt) r->vorbr.wunsch = wert;
    if (passt && e->gueltig) e->wert = wert;
    j->wert = r->vorbr.wunsch;
    job_fertig(r, j, passt ? RR_OK : RR_GRENZE);
    return j->id;
}

void n_regel_vorbr_beginnen(n_regel_t *r, int32_t wunsch, int32_t ist)
{
    r->vorbr.an = true;
    r->vorbr.wunsch = wunsch;
    r->vorbr.ist = ist;
    if (r->einst[RR_E_VORBRUEHEN_AN].gueltig) r->einst[RR_E_VORBRUEHEN_AN].wert = wunsch;
}

void n_regel_vorbr_ende(n_regel_t *r) { r->vorbr.an = false; }

uint32_t n_regel_vorbr_stellen(n_regel_t *r, int32_t wert) { return einst_auftrag(r, RR_E_VORBRUEHEN_AN, wert, 0); }

bool n_regel_vorbr_offen(const n_regel_t *r)
{
    for (int i = 0; i < NRG_JOBS; i++) {
        const nrg_job_t *j = &r->job[i];
        if (j->id && j->art == NRG_A_EINST_SCHREIBEN && j->schluessel == RR_E_VORBRUEHEN_AN && j->stand != NRG_J_FERTIG) return true;
    }
    return false;
}

bool n_regel_vorbr_an(const n_regel_t *r)
{
    const nrg_einst_t *an = n_regel_einst(r, RR_E_VORBRUEHEN_AN);
    return an && (r->vorbr.an ? r->vorbr.ist : an->wert) == 1;
}

const nrg_job_t *n_regel_job(const n_regel_t *r, uint32_t id)
{
    if (!id) return NULL;
    for (int i = 0; i < NRG_JOBS; i++)
        if (r->job[i].id == id) return &r->job[i];
    return NULL;
}

bool n_regel_vorbrueht(const n_regel_t *r)
{
    return r && n_regel_vorbr_an(r) && r->status_da && r->status.zustand == RR_Z_BEZUG && !r->status.bezug_ds;
}

const nrg_einst_t *n_regel_einst(const n_regel_t *r, uint16_t schluessel)
{
    if (schluessel >= RR_E_ANZAHL || !r->einst[schluessel].gueltig) return NULL;
    return &r->einst[schluessel];
}

const nrg_ereignis_t *n_regel_ereignis(const n_regel_t *r, uint32_t nr)
{
    if (nr == 0 || nr > r->ereignis_n || r->ereignis_n - nr >= NRG_EREIGNISSE) return NULL;
    return &r->ereignis[(nr - 1) % NRG_EREIGNISSE];
}

// ------------------------------------------------------------------ Am Display des Mainboards bedient (nur Originalplatine)
static const uint8_t BEDIENBAR[NRG_BEDIENBAR] = {
    [NRG_B_SOLL_KAFFEE] = RR_E_SOLL_KAFFEE, [NRG_B_SOLL_DAMPF] = RR_E_SOLL_DAMPF,
    [NRG_B_DAMPF_AN] = RR_E_DAMPF_AN, [NRG_B_ECO_AN] = RR_E_ECO_AN};

static void status_vergleichen(n_regel_t *r, const rr_status_t *neu)
{
    if (!r->status_da || n_regel_geraet(r) != RR_G_ORIGINALPLATINE) return;
    if (neu->soll_kaffee != r->status.soll_kaffee) r->lesen_sofort |= 1u << NRG_B_SOLL_KAFFEE;
    // Dampfkessel aus meldet Soll 0
    if (neu->soll_dampf != r->status.soll_dampf) r->lesen_sofort |= 1u << NRG_B_SOLL_DAMPF | 1u << NRG_B_DAMPF_AN;
}

// Vor dem Übernehmen eines gelesenen Werts: anders als im Cache, also von jemand anderem geändert?
static void fremd_merken(n_regel_t *r, const rr_einst_wert_t *w)
{
    const nrg_einst_t *alt = n_regel_einst(r, w->schluessel);
    if (!alt || alt->wert == w->wert || n_regel_geraet(r) != RR_G_ORIGINALPLATINE) return;
    // Doch von N: Der Auftrag kam an, nur alle Antworten gingen verloren
    for (int i = 0; i < NRG_JOBS; i++) {
        const nrg_job_t *j = &r->job[i];
        if (j->id && j->art == NRG_A_EINST_SCHREIBEN && j->schluessel == w->schluessel && j->arg == w->wert &&
            j->stand == NRG_J_FERTIG && j->ergebnis == NRG_E_ZEIT)
            return;
    }
    for (int b = 0; b < NRG_BEDIENBAR; b++)
        if (BEDIENBAR[b] == w->schluessel) r->fremd |= (uint8_t)(1u << b);
}

// ------------------------------------------------------------------ Nur Originalplatine: durchreichen, Diagnose, Lader
static void zusatz_geben(n_regel_t *r, uint8_t typ, const uint8_t *nutz, size_t n)
{
    for (int i = 0; i < NRG_ZUSATZ; i++)
        if (r->zusatz[i].f) r->zusatz[i].f(r->zusatz[i].ctx, typ, nutz, n, r->jetzt_ms);
}

static void lader_meldung(n_regel_t *r, const rr_lader_antwort_t *a)
{
    r->lader = *a;
    r->lader_ms = r->jetzt_ms;
    if (r->lader_da) return;
    // Das Programm läuft nicht mehr: Offenes ist verloren, und nach seiner Rückkehr beginnt alles von vorn
    r->lader_da = true;
    r->stufe = NRG_HALLO;
    r->hallo_ms = -1;
    r->lese_offen = false;
    r->diag_da = false;
    for (int i = 0; i < NRG_JOBS; i++)
        if (r->job[i].id && r->job[i].stand != NRG_J_FERTIG) job_fertig(r, &r->job[i], NRG_E_LADER);
}

static void kalender_schritt(n_regel_t *r)
{
    if (r->kalender_job) {
        const nrg_job_t *j = n_regel_job(r, r->kalender_job);
        if (j && j->stand != NRG_J_FERTIG) return;
        r->kalender_job = 0;
        // Kennt der Kern den Befehl nicht, bleibt es dabei, bis sich der Chip neu meldet
        if (!j || (j->ergebnis != RR_OK && j->ergebnis != RR_UNBEKANNT)) {
            r->kalender_offen = true;
            r->kalender_ab_ms = r->jetzt_ms + NRG_NOCHMAL_MS;
        }
    }
    if (!r->kalender_offen || r->kalender_soll < 0 || r->jetzt_ms < r->kalender_ab_ms) return;
    r->kalender_job = n_regel_befehl(r, RR_B_ANZEIGE_KALENDER, r->kalender_soll, 0);
    // Schon jetzt erledigt: Was sich bis zur Antwort ändert, setzt es wieder
    if (r->kalender_job) r->kalender_offen = false;
}

// Licht und Abdunkeln: Der Chip hält beides nur im RAM
static void licht_schritt(n_regel_t *r, uint16_t ab, uint8_t befehl, int32_t soll, bool *offen, uint32_t *job, int64_t *ab_ms)
{
    if (!r->hallo_da || r->hallo.fw_version < ab) return;   // ältere Software bekommt ihn nie
    if (r->anz_roh_ms && r->jetzt_ms - r->anz_roh_ms < RR_ANZ_ROH_S * 1000) return;
    if (*job) {
        const nrg_job_t *j = n_regel_job(r, *job);
        if (j && j->stand != NRG_J_FERTIG) return;
        *job = 0;
        if (!j || (j->ergebnis != RR_OK && j->ergebnis != RR_UNBEKANNT)) {
            *offen = true;
            *ab_ms = r->jetzt_ms + NRG_NOCHMAL_MS;
        }
    }
    if (!*offen || soll < 0 || r->jetzt_ms < *ab_ms) return;
    *job = n_regel_befehl(r, befehl, soll, 0);
    if (*job) *offen = false;
}

// Mit takt_korrektur geschrieben oder gelesen
static void takt_einst(n_regel_t *r, uint16_t schluessel)
{
    if (schluessel == RR_E_TAKT_KORREKTUR && r->einst[schluessel].gueltig) ntk_korrektur(&r->takt, r->einst[schluessel].wert);
}

// ------------------------------------------------------------------ Empfang
static void einst_uebernehmen(n_regel_t *r, const rr_einst_wert_t *w, bool wert_gilt)
{
    if (w->schluessel >= RR_E_ANZAHL) return;
    nrg_einst_t *e = &r->einst[w->schluessel];
    if (!e->gueltig && !wert_gilt) return;   // Ablehnung ohne bekannten Stand: nichts zwischenspeichern
    if (!e->gueltig) r->gelesen++;
    e->gueltig = true;
    if (wert_gilt) e->wert = w->wert;
    if (r->vorbr.an && w->schluessel == RR_E_VORBRUEHEN_AN) {
        if (wert_gilt) r->vorbr.ist = w->wert;
        e->wert = r->vorbr.wunsch;
    }
    e->min = w->min;
    e->max = w->max;
    if (wert_gilt) takt_einst(r, w->schluessel);
}

static void rahmen(n_regel_t *r)
{
    rr_empfang_t *e = &r->emp;
    const bool original = n_regel_geraet(r) == RR_G_ORIGINALPLATINE;
    if (e->typ == RR_LADER_ANTWORT && original) {   // zählt nicht als Verbindung zum Programm
        rr_lader_antwort_t a;
        size_t daten;
        if (!rr_unpack_lader_antwort(e->nutz, e->nutz_n, &a, &daten)) return;
        lader_meldung(r, &a);
        zusatz_geben(r, e->typ, e->nutz, e->nutz_n);
        return;
    }
    r->lader_da = false;
    r->letzter_rahmen_ms = r->jetzt_ms;
    r->verloren_gemeldet = false;
    switch (e->typ) {
    case RR_HALLO_ANTWORT: {
        rr_hallo_antwort_t h;
        if (!rr_unpack_hallo_antwort(e->nutz, e->nutz_n, &h)) break;
        r->hallo = h;
        r->hallo_da = true;
        r->hallo_antworten++;
        r->hallos_offen = 0;
        // Nach jedem HALLO alle Einstellungen neu einlesen (der STM32 kann neu gestartet sein)
        r->stufe = NRG_LESEN;
        r->lese_index = 0;
        r->lese_offen = false;
        r->lese_versuche = 0;
        r->diag_da = false;
        r->diag_frage_ms = -1;
        r->diag_fremd = false;
        if (r->kalender_soll >= 0) r->kalender_offen = true;
        r->kalender_ab_ms = r->jetzt_ms;
        if (r->licht_soll >= 0) r->licht_offen = true;   // der Chip hält ihn nur im RAM
        if (r->schoner_soll >= 0) r->schoner_offen = true;
        r->licht_ab_ms = r->schoner_ab_ms = r->jetzt_ms;
        break;
    }
    case RR_STATUS: {
        rr_status_t s;
        if (!rr_unpack_status(e->nutz, e->nutz_n, &s)) break;
        status_vergleichen(r, &s);
        if (original) ntk_status(&r->takt, s.laufzeit_ms, r->jetzt_ms);
        r->status = s;
        r->status_da = true;
        r->status_ms = r->jetzt_ms;
        r->status_n++;
        // Der STM32 sieht uns nicht (z. B. nach seinem Neustart): neu vorstellen
        if (!(s.flags & RR_FL_VERBINDUNG) && r->stufe >= NRG_LESEN && r->jetzt_ms - r->hallo_ms > 1500) r->stufe = NRG_HALLO;
        if (r->status_hook) r->status_hook(r->status_hook_ctx, &r->status, r->jetzt_ms);
        break;
    }
    case RR_ROH: {
        rr_roh_t x;
        if (!rr_unpack_roh(e->nutz, e->nutz_n, &x)) break;
        r->roh = x;
        r->roh_da = true;
        r->roh_ms = r->jetzt_ms;
        break;
    }
    case RR_EREIGNIS: {
        rr_ereignis_t ev;
        if (!rr_unpack_ereignis(e->nutz, e->nutz_n, &ev)) break;
        nrg_ereignis_t *z = &r->ereignis[r->ereignis_n % NRG_EREIGNISSE];
        r->ereignis_n++;
        z->nr = r->ereignis_n;
        z->ms = r->jetzt_ms;
        z->e = ev;
        if (ev.art == RR_EV_ABSTIMMUNG && (ev.a == 0 || ev.a == 1))   // b = Kp ×1000, 0 = abgebrochen
            r->at_stand[ev.a] = ev.b > 0 ? NRG_AT_FERTIG : NRG_AT_ABGEBROCHEN;
        if (ev.art == RR_EV_EINRICHTUNG || ev.art == RR_EV_ABSTIMMUNG) {   // der STM32 hat Einstellungen geändert
            r->nach_alle = true;
            r->nach_index = 0;
        }
        break;
    }
    case RR_ANTWORT: {
        rr_antwort_t a;
        if (!rr_unpack_antwort(e->nutz, e->nutz_n, &a)) break;
        r->antworten++;
        nrg_job_t *j = job_im_flug(r);
        if (a.auf_typ == RR_BEFEHL && j && j->art == NRG_A_BEFEHL && j->folge == a.auf_folge) {
            job_fertig(r, j, a.ergebnis);
            if (j->befehl == RR_B_WERKSEINSTELLUNG && a.ergebnis == RR_OK && n_regel_geraet(r) == RR_G_ORIGINALPLATINE) {
                r->vorbr.wunsch = rr_einst_info(RR_E_VORBRUEHEN_AN)->werk;
                r->nach_alle = true;
                r->nach_index = 0;
            }
        } else if (a.auf_typ == RR_HALLO) { /* Quittung des HALLO; die Einstellungen folgen mit HALLO_ANTWORT */ }
        else if (original && a.auf_typ == RR_DIAG_LESEN) r->diag_fremd = a.ergebnis == RR_UNBEKANNT;
        else if (original && (a.auf_typ == RR_ANZ_SCHREIBEN || a.auf_typ == RR_MINI || a.auf_typ == RR_ANZ_ROH)) zusatz_geben(r, e->typ, e->nutz, e->nutz_n);
        else r->doppelte++;   // zu spät, doppelt oder für einen anderen Auftrag
        break;
    }
    case RR_EINST: {
        rr_einst_wert_t w;
        if (!rr_unpack_einst_wert(e->nutz, e->nutz_n, &w)) break;
        nrg_job_t *j = job_im_flug(r);
        if (j && j->art == NRG_A_EINST_SCHREIBEN && j->schluessel == w.schluessel) {
            j->wert = w.wert;
            j->min = w.min;
            j->max = w.max;
            einst_uebernehmen(r, &w, w.ergebnis == RR_OK);
            job_fertig(r, j, w.ergebnis);
        } else if (r->lese_offen && r->lese_index == w.schluessel) {
            fremd_merken(r, &w);
            einst_uebernehmen(r, &w, true);
            r->lese_offen = false;
            r->lese_versuche = 0;
            r->lese_index++;
        } else {
            r->fremde++;
        }
        break;
    }
    case RR_DIAG: {
        rr_diag_t d;
        if (!original || !rr_unpack_diag(e->nutz, e->nutz_n, &d)) {
            r->fremde++;
            break;
        }
        r->diag = d;
        r->diag_da = true;
        r->diag_ms = r->jetzt_ms;
        ntk_verworfen(&r->takt, d.eeprom >> 3 & 1);
        zusatz_geben(r, e->typ, e->nutz, e->nutz_n);
        break;
    }
    case RR_ANZEIGE: {
        rr_anzeige_t a;
        if (!original || !rr_unpack_anzeige(e->nutz, e->nutz_n, &a)) {
            r->fremde++;
            break;
        }
        if (a.art == RR_ANZ_DA && r->kalender_soll >= 0) r->kalender_offen = true;
        if (a.art == RR_ANZ_DA && r->licht_soll >= 0) {
            r->licht_offen = true;
            r->licht_ab_ms = r->jetzt_ms;
            r->anz_roh_ms = 0;          // nach dem Roh-Modus meldet der Kern das Display neu
        }
        if (a.art == RR_ANZ_DA && r->schoner_soll >= 0) {
            r->schoner_offen = true;
            r->schoner_ab_ms = r->jetzt_ms;
            r->anz_roh_ms = 0;
        }
        zusatz_geben(r, e->typ, e->nutz, e->nutz_n);
        break;
    }
    case RR_ANZ_ROH_ANTWORT:
        if (original) zusatz_geben(r, e->typ, e->nutz, e->nutz_n);
        else r->fremde++;
        break;
    default: r->fremde++; break;
    }
}

void n_regel_rein(n_regel_t *r, const uint8_t *daten, size_t n, int64_t ms)
{
    if (r->flash_ruhe) return;
    r->jetzt_ms = ms;
    const uint32_t versionen = r->emp.versions_fehler;
    for (size_t i = 0; i < n; i++)
        if (rr_empfang_byte(&r->emp, daten[i])) rahmen(r);
    if (r->emp.versions_fehler != versionen) r->version_ms = ms;
}

// ------------------------------------------------------------------ Takt
void n_regel_schritt(n_regel_t *r, int64_t ms)
{
    r->jetzt_ms = ms;
    if (r->flash_ruhe || im_lader(r)) return;   // der Lader versteht nur RR_LADER (n_lader.c)
    const bool verb = n_regel_verbunden(r);
    if (!verb && r->letzter_rahmen_ms >= 0 && r->stufe >= NRG_LESEN) {
        // Verbindung verloren: neu vorstellen, Einlesen abbrechen
        r->stufe = NRG_HALLO;
        r->lese_offen = false;
    }
    if (!verb && r->letzter_rahmen_ms >= 0 && !r->verloren_gemeldet) {
        r->verloren_gemeldet = true;
        r->verluste++;
    }

    // HALLO: beim Start und nach jedem Verlust, bis HALLO_ANTWORT kommt
    if (r->stufe == NRG_HALLO && (r->hallo_ms < 0 || ms - r->hallo_ms >= NRG_HALLO_MS)) hallo_senden(r);

    // Auftrag im Flug: wiederholen oder aufgeben
    nrg_job_t *flug = job_im_flug(r);
    if (flug && haelt_zurueck(r, flug)) {   // Antwort fehlt und der Bezug läuft: keine Wiederholung mitten hinein
        flug->stand = NRG_J_WARTET;
        flug->versuche = 0;
        flug = NULL;
    }
    if (flug) {
        if (ms - flug->gesendet_ms >= RR_WIEDERHOLEN_MS) {
            if (flug->versuche <= RR_WIEDERHOLUNGEN) {
                job_senden(r, flug);
            } else {
                r->zeitueberschreitungen++;
                job_fertig(r, flug, NRG_E_ZEIT);
            }
        }
    } else if (r->lese_offen) {
        if (ms - r->lese_ms >= RR_WIEDERHOLEN_MS) {
            if (r->lese_versuche <= RR_WIEDERHOLUNGEN) {
                lesen_senden(r);
            } else {   // dieser Schlüssel bleibt ungelesen
                r->zeitueberschreitungen++;
                r->lese_offen = false;
                r->lese_versuche = 0;
                r->lese_index++;
            }
        }
    } else {
        // Nichts im Flug: zuerst Aufträge, dann Einlesen
        nrg_job_t *j = job_naechster(r);
        if (j) {
            if (!verb) {   // niemand da, der antworten könnte
                job_fertig(r, j, NRG_E_ZEIT);
            } else {
                j->folge = neue_folge(r);
                job_senden(r, j);
            }
        } else if (r->stufe == NRG_LESEN) {
            if (r->lese_index >= RR_E_ANZAHL) r->stufe = NRG_BEREIT;
            else lesen_senden(r);
        } else if (r->stufe == NRG_BEREIT && verb && r->lesen_sofort) {
            int b = 0;
            while (!(r->lesen_sofort >> b & 1)) b++;
            r->lesen_sofort &= (uint8_t)~(1u << b);
            r->lese_index = BEDIENBAR[b];
            lesen_senden(r);
        } else if (r->stufe == NRG_BEREIT && verb && r->lesen_eine) {
            r->lese_index = (uint16_t)(r->lesen_eine - 1);
            r->lesen_eine = 0;
            lesen_senden(r);
        } else if (r->stufe == NRG_BEREIT && verb && (r->nach_alle || ms - r->nach_ms >= NRG_NACHLESEN_MS)) {
            r->nach_ms = ms;
            r->nach_bedien = !r->nach_bedien && !r->nach_alle && n_regel_geraet(r) == RR_G_ORIGINALPLATINE;
            if (r->nach_bedien) {
                r->lese_index = BEDIENBAR[r->bedien_index];
                r->bedien_index = (uint8_t)((r->bedien_index + 1) % NRG_BEDIENBAR);
            } else {
                r->lese_index = r->nach_index;
                r->nach_index = (uint16_t)((r->nach_index + 1) % RR_E_ANZAHL);
                if (r->nach_index == 0) r->nach_alle = false;
            }
            lesen_senden(r);
        }
    }

    // Originalplatine: Diagnose und Schalter „Kalender“ neben den Aufträgen
    if (verb && r->stufe >= NRG_LESEN && n_regel_geraet(r) == RR_G_ORIGINALPLATINE) {
        if (!r->diag_fremd && (r->diag_frage_ms < 0 || ms - r->diag_frage_ms >= NRG_DIAG_MS)) {
            r->diag_frage_ms = ms;
            senden(r, RR_DIAG_LESEN, neue_folge(r), NULL, 0);
        }
        kalender_schritt(r);
        licht_schritt(r, RR_ANZ_LICHT_AB, RR_B_ANZEIGE_LICHT, r->licht_soll, &r->licht_offen, &r->licht_job, &r->licht_ab_ms);
        licht_schritt(r, RR_SCHONER_AB, RR_B_ANZEIGE_SCHONER, r->schoner_soll, &r->schoner_offen, &r->schoner_job, &r->schoner_ab_ms);
    }

    // Lebenszeichen, wenn sonst nichts ging
    if (ms - r->gesendet_ms >= RR_HERZ_MS * 3 / 4) senden(r, RR_HERZ, 0, NULL, 0);
}

// ------------------------------------------------------------------ Abfragen
bool n_regel_verbunden(const n_regel_t *r)
{
    return !r->lader_da && r->letzter_rahmen_ms >= 0 && r->jetzt_ms - r->letzter_rahmen_ms <= RR_VERBINDUNG_WEG_MS;
}

nrg_lage_t n_regel_lage(const n_regel_t *r)
{
    if (r->flash_ruhe) return (nrg_lage_t)r->ruhe_lage;
    if (im_lader(r)) return NRG_L_LADER;
    if (n_regel_verbunden(r)) return !r->ohne_senden && r->hallos_offen >= NRG_HALLOS_OFFEN ? NRG_L_EINSEITIG : NRG_L_OK;
    return r->version_ms >= 0 && r->jetzt_ms - r->version_ms <= RR_VERBINDUNG_WEG_MS ? NRG_L_VERSION : NRG_L_STILL;
}

const char *n_regel_lage_text(int lage)
{
    static const char *const T[] = {"still", "ok", "einseitig", "version", "lader", "update"};
    return lage >= 0 && lage < (int)(sizeof T / sizeof T[0]) ? T[lage] : "?";
}

int64_t n_regel_status_alter(const n_regel_t *r)
{
    return r->status_da && r->status_ms >= 0 ? r->jetzt_ms - r->status_ms : -1;
}

void n_regel_nachlesen(n_regel_t *r, uint16_t schluessel)
{
    if (schluessel < RR_E_ANZAHL) r->lesen_eine = (uint16_t)(schluessel + 1);
}

bool n_regel_zusatz(n_regel_t *r, nrg_zusatz_fn f, void *ctx)
{
    int frei = -1;
    for (int i = NRG_ZUSATZ - 1; i >= 0; i--) {
        if (r->zusatz[i].f == f && r->zusatz[i].ctx == ctx) return true;
        if (!r->zusatz[i].f) frei = i;
    }
    if (frei < 0) return false;
    r->zusatz[frei].f = f;
    r->zusatz[frei].ctx = ctx;
    return true;
}

bool n_regel_roh(n_regel_t *r, uint8_t typ, const uint8_t *nutz, size_t n)
{
    if (r->ohne_senden || r->flash_ruhe || n > RR_NUTZ_MAX || n_regel_geraet(r) != RR_G_ORIGINALPLATINE ||
        r->stufe < NRG_LESEN || !n_regel_verbunden(r))
        return false;
    if (typ == RR_BEFEHL) {
        uint8_t befehl;
        int32_t arg;
        return rr_unpack_befehl(nutz, n, &befehl, &arg) && n_regel_befehl(r, befehl, arg, 0) != 0;
    }
    if (r->leitung_frei_us - r->jetzt_ms * 1000 > NRG_STAU_US) return false;
    senden(r, typ, neue_folge(r), nutz, n);
    if (typ == RR_ANZ_ROH) r->anz_roh_ms = n ? r->jetzt_ms : 0;
    return true;
}

const rr_diag_t *n_regel_diag(const n_regel_t *r, int64_t *alter_ms)
{
    if (!r->diag_da) return NULL;
    if (alter_ms) *alter_ms = r->jetzt_ms - r->diag_ms;
    return &r->diag;
}

const rr_lader_antwort_t *n_regel_lader(const n_regel_t *r, int64_t *alter_ms)
{
    if (!im_lader(r)) return NULL;
    if (alter_ms) *alter_ms = r->jetzt_ms - r->lader_ms;
    return &r->lader;
}

void n_regel_kalender(n_regel_t *r, bool an)
{
    if (r->kalender_soll == (int8_t)an) return;
    r->kalender_soll = (int8_t)an;
    r->kalender_offen = true;
    r->kalender_ab_ms = r->jetzt_ms;
}

void n_regel_licht(n_regel_t *r, int32_t arg)
{
    if (r->licht_soll == arg) return;
    r->licht_soll = arg;
    r->licht_offen = true;
    r->licht_ab_ms = r->jetzt_ms;
}

void n_regel_schoner(n_regel_t *r, int32_t arg)
{
    if (r->schoner_soll == arg) return;
    r->schoner_soll = arg;
    r->schoner_offen = true;
    r->schoner_ab_ms = r->jetzt_ms;
}

uint32_t n_regel_takt_uebernehmen(n_regel_t *r, uint32_t absicht)
{
    ntk_ergebnis_t e;
    ntk_ergebnis(&r->takt, &e);
    return e.vorschlag_da && e.noetig ? n_regel_einst_schreiben(r, RR_E_TAKT_KORREKTUR, e.vorschlag, absicht) : 0;
}

bool n_regel_bereit(const n_regel_t *r)
{
    return r->gelesen >= RR_E_ANZAHL;
}

void n_regel_neu_beginnen(n_regel_t *r)
{
    memset(r, 0, offsetof(n_regel_t, senden));
    r->stufe = NRG_HALLO;
    r->letzter_rahmen_ms = -1;
    r->hallo_ms = -1;
    r->status_ms = -1;
    r->roh_ms = -1;
    r->gesendet_ms = -1000000;
    r->version_ms = -1;
    r->diag_frage_ms = -1;
    r->flash_prozent = -1;
    rr_empfang_init(&r->emp);
}

void n_regel_init(n_regel_t *r, nrg_senden_fn sende, void *ctx, uint16_t s3_version, uint8_t folge_start)
{
    memset(r, 0, sizeof *r);
    r->senden = sende;
    r->ctx = ctx;
    r->s3_version = s3_version;
    r->folge = folge_start;
    r->kalender_soll = -1;
    r->licht_soll = r->schoner_soll = -1;
    ntk_init(&r->takt);
    n_regel_neu_beginnen(r);
}

int n_regel_geraet(const n_regel_t *r)
{
    const int vorgabe = r->geraet_vorgabe != RR_G_NICHT_GENANNT ? r->geraet_vorgabe : RR_G_ERSATZPLATINE;
    const int genannt = r->hallo_da ? r->hallo.geraet : RR_G_NICHT_GENANNT;
    // An der Trägerplatine kann kein STM32 der Ersatzplatine hängen: Diese Kennung zählt dort nicht (kein Update anbieten)
    if (genannt == RR_G_NICHT_GENANNT || genannt == RR_G_ERSATZPLATINE) return vorgabe;
    return genannt;
}

void n_regel_at_merken(n_regel_t *r, int kessel)
{
    if (kessel < 0 || kessel > 1) return;
    const uint16_t kp = kessel == 0 ? RR_E_K_KP : RR_E_D_KP;
    bool alle = true;
    for (int i = 0; i < 3; i++) alle = alle && r->einst[kp + i].gueltig;
    r->at_stand[kessel] = NRG_AT_LAEUFT;
    if (!alle) return;   // Cache unvollständig: lieber keine alten Werte als falsche
    for (int i = 0; i < 3; i++) r->at_alt[kessel][i] = r->einst[kp + i].wert;
    r->at_alt_da[kessel] = true;
}

void n_regel_ruhe(n_regel_t *r, bool ruhe)
{
    if (ruhe == r->flash_ruhe) return;
    r->flash_ruhe = ruhe;
    r->ruhe_lage = NRG_L_UPDATE;
    if (ruhe) {
        for (int i = 0; i < NRG_JOBS; i++)
            if (r->job[i].id && r->job[i].stand != NRG_J_FERTIG) job_fertig(r, &r->job[i], NRG_E_ZEIT);
        r->lese_offen = false;
        r->stufe = NRG_AUS;
        return;
    }
    // Nach dem Update: ganz neu anfangen (HALLO, Einstellungen lesen)
    rr_empfang_init(&r->emp);
    r->stufe = NRG_HALLO;
    r->hallo_ms = -1;
    r->letzter_rahmen_ms = -1;
    r->status_da = false;
    r->status_ms = -1;
    r->hallo_da = false;
    r->roh_da = false;
    memset(r->einst, 0, sizeof r->einst);
    r->gelesen = 0;
    r->lese_index = 0;
    r->lese_offen = false;
    r->verloren_gemeldet = false;
    r->lader_da = r->diag_da = false;
    r->hallos_offen = 0;
    r->version_ms = -1;
}

const char *n_regel_stufe_text(int s)
{
    switch (s) {
    case NRG_AUS: return "aus";
    case NRG_HALLO: return "verbindet";
    case NRG_LESEN: return "liest Einstellungen";
    case NRG_BEREIT: return "bereit";
    default: return "?";
    }
}

const char *n_regel_ergebnis_text(int e)
{
    switch (e) {
    case RR_OK: return "ok";
    case RR_ABGELEHNT: return "abgelehnt";
    case RR_UNBEKANNT: return "unbekannt";
    case RR_FALSCHER_ZUSTAND: return "falscher Zustand";
    case RR_GRENZE: return "außerhalb der Grenzen";
    case RR_FEHLER_AKTIV: return "Fehler aktiv";
    case RR_URSACHE_BESTEHT: return "Ursache besteht noch";
    case RR_KEINE_KENNLINIE: return "keine Kennlinie";
    case RR_FLASH: return "Speichern fehlgeschlagen";
    case RR_SCHALTER_AUS: return "Netzschalter der Maschine ist aus";
    case NRG_E_ZEIT: return "keine Antwort vom Regelrechner";
    case NRG_E_LADER: return "Platine steht im Lader, ihr Programm läuft nicht";
    default: return "unbekanntes Ergebnis";
    }
}
