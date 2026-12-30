// Quelle „Regelrechner“ im Kern: STATUS und EREIGNIS des STM32 (Ersatzplatine) oder unserer eigenen Software auf der
// Originalplatine (Trägerplatine, n_platine.h) füllen die bestehenden Wert-IDs des Protokolls (protokoll.yaml), Absichten
// gehen als BEFEHL oder EINST_SCHREIBEN an den Regelrechner.
//
// Weg der Werte: n_regel_t (Leitung) hält den letzten STATUS und den Einstellungs-Cache. Der Kern ruft je Schritt
// nrk_messwerte(); das schreibt k->mess[] für alle hier gelisteten Werte, genau dort, wo sonst die Wörter der
// Display-Leitung ausgewertet werden. Danach läuft alles unverändert: Zustandsautomat, Bereitschaft, Aufheizungen,
// Bezüge, Verlauf, Matter, Web, Rezepte, Logbuch. Neue Werte der Ersatzplatine (Sonden, Drücke, Ströme, Stellgrößen,
// Platinentemperatur, Fehlerbits, Einrichtungsschritt) stehen im Zustand unter „regel“ und unter /api/v1/regel/*.
//
// Zuordnung (STM32 → Wert-ID):
//   t_kaffee, t_dampf           kessel.kaffee.ist, kessel.dampf.ist         (0,01 °C → °C)
//   Einstellung soll_*          kessel.*.soll        (Cache; ohne Cache der wirksame Sollwert aus dem STATUS)
//   Einstellung dampf_an        kessel.dampf.an
//   Einstellung eco_an          eco.einstellung
//   stell_* > 0                 kessel.*.heizt
//   Zustand = Standby           maschine.standby     (auch EINRICHTUNG ohne laufenden Schritt: Heizen gesperrt)
//   Zustand = Eco               eco.an
//   Zustand = Bezug             bezug.laeuft;  bezug_ds / 10 = bezug.dauer_s
//   Zustand = Fehler            fehler.nummer = wichtigster aus fehler_verriegelt | fehler_aktiv
//   verriegelter Fehler, der eine Heizung oder das Füllen sperrt (F01, F02, F04–F09, F12, F13, F23), auch ohne Zustand Fehler:
//                               fehler.nummer = wichtigster davon (sonst 0). Sonst sähe die Oberfläche „aufheizen“,
//                               obwohl ein Kessel nie heizt (Integrationstest firmware/integration, Fall NTC offen).
//   Fehlerbit 19                maschine.wasser_niedrig
// Meldungen ohne Sperre (z. B. F03, F18, F19, F20, F25) machen die Maschine nicht zu „fehler“; sie stehen unter regel.fehler.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "n_api_flash.h"
#include "n_intern.h"
#include "n_platine.h"
#include "n_waage_kern.h"

#define ZEIT_ALLE_MS 600000     // BEFEHL ZEIT und ORTSZEIT alle 10 min
#define ORTSZEIT_NOCHMAL_MS 2000   // nach Ablehnung oder ohne Antwort
#define ORTSZEIT_FEHLT_MS 15000    // so oft, solange im STATUS RR_FL_UHR fehlt
#define STATUS_GUELTIG_MS NRG_ENDE_STATUS_MS

// ------------------------------------------------------------------ Anbinden
static const int ABGEBILDET[] = {
    RP_W_MASCHINE_STANDBY,  RP_W_ECO_AN,           RP_W_ECO_EINSTELLUNG,     RP_W_KESSEL_KAFFEE_IST,
    RP_W_KESSEL_DAMPF_IST,  RP_W_KESSEL_KAFFEE_SOLL, RP_W_KESSEL_DAMPF_SOLL, RP_W_KESSEL_KAFFEE_HEIZT,
    RP_W_KESSEL_DAMPF_HEIZT, RP_W_KESSEL_DAMPF_AN, RP_W_BEZUG_LAEUFT,        RP_W_BEZUG_DAUER_S,
    RP_W_FEHLER_NUMMER,     RP_W_MASCHINE_WASSER_NIEDRIG, RP_W_MASCHINE_LECK, RP_W_NETZ_LEISTUNG_W,
    RP_W_MASCHINE_GEFAHR,
};
_Static_assert(sizeof ABGEBILDET / sizeof ABGEBILDET[0] == NRK_ABGEBILDET, "NRK_ABGEBILDET in n_intern.h nachziehen");

// Strommessung und immer angeschlossener Lecksensor: nur die Ersatzplatine. Auf der Originalplatine bleiben diese Werte so, wie der Vertrag
// sie kennt (die Weboberfläche zeigt sie dann nicht als vorhanden). Der Lecksensor kommt dazu, sobald sie ihn meldet (ab 1.21).
static bool nur_ersatz(int w) { return w == RP_W_MASCHINE_LECK || w == RP_W_NETZ_LEISTUNG_W; }

bool nrk_ersatz(const n_kern_t *k) { return k->rg && n_regel_geraet(k->rg) == RR_G_ERSATZPLATINE; }

static const char *fehler_titel_regel(int nr)
{
    const char *t = rr_fehler_text(nr);
    return t && t[0] ? t : NULL;
}

bool n_kern_ruhe_dunkel(const n_kern_t *k)
{
    const n_regel_t *r = k->rg;
    if (!r || !r->status_da) return false;
    // Netzschalter und Hauptrelais als Signale gibt es nur auf der Ersatzplatine: auf dem Original zählt nur der Standby
    if (nrk_ersatz(k) && !(r->status.netz & RR_N_SCHALTER)) return true;
    return r->status.zustand == RR_Z_STANDBY;
}

bool n_kern_hebel(const n_kern_t *k, bool *standby, bool *oben)
{
    const n_regel_t *r = k->rg;
    if (!r || !r->status_da || strcmp(nrk_verbindung(k), "ok") != 0) return false;
    *standby = r->status.zustand == RR_Z_STANDBY;
    *oben = r->status.eingaenge >> RR_I_HEBEL & 1u;
    return true;
}

// Zurück zur Display-Leitung: Status und Herkunft wieder wie im Vertrag
static void loesen(n_kern_t *k)
{
    nei_loesen(k);
    for (int i = 0; i < NRK_ABGEBILDET; i++) {
        const int w = ABGEBILDET[i];
        if (!k->regel_wert[w]) continue;
        k->v.werte[w].status = k->regel_alt[i].status;
        k->v.werte[w].herkunft = k->regel_alt[i].herkunft;
    }
    memset(k->regel_wert, 0, sizeof k->regel_wert);
    k->rg->status_hook = NULL;
    k->rg->status_hook_ctx = NULL;
    k->rg = NULL;
    k->fehler_titel = NULL;
    ndg_loesen(k);
}

// Neue Verbindung: sofort schicken, auch wenn die vorige Gegenstelle den Befehl nicht kannte
static void ortszeit_neu(n_kern_t *k)
{
    k->regel_oz_ab_ms = k->regel_oz_ok_ms = N_KEINE;
    k->regel_oz_job = 0;
    k->regel_oz_stumm = false;
}

// Die Werte kommen gemessen vom Regelrechner. Was am Original offen war (Quelle fehlte), ist hier belegt.
static void wert_binden(n_kern_t *k, int w)
{
    nv_wert_t *def = &k->v.werte[w];
    k->regel_wert[w] = true;
    if (def->status == RP_ST_OFFEN || def->status == RP_ST_HYPOTHESE || def->status == RP_ST_GEPLANT) def->status = RP_ST_BELEGT;
    def->herkunft = "gemessen";
}

void n_kern_regel_anbinden(n_kern_t *k, n_regel_t *r)
{
    if (k->rg) loesen(k);
    if (!r) return;
    k->rg = r;
    k->fehler_titel = fehler_titel_regel;
    k->regel_job = 0;
    k->regel_ereignis_gesehen = r->ereignis_n;
    k->regel_hallo_gesehen = r->hallo_antworten;
    k->regel_zeit_ms = N_KEINE;
    k->regel_lage = NRG_L_STILL;
    ortszeit_neu(k);
    nsv_anbinden(k);
    const bool ersatz = nrk_ersatz(k);
    for (int i = 0; i < NRK_ABGEBILDET; i++) {
        const int w = ABGEBILDET[i];
        k->regel_alt[i].status = k->v.werte[w].status;
        k->regel_alt[i].herkunft = k->v.werte[w].herkunft;
        if (ersatz || !nur_ersatz(w)) wert_binden(k, w);
    }
    // Leistung: Gesamtstrom × Nennspannung 230 V (die Netzspannung wird nicht gemessen), darum „abgeleitet“, nicht „gemessen“
    if (ersatz) k->v.werte[RP_W_NETZ_LEISTUNG_W].herkunft = "abgeleitet";
    ndg_anbinden(k);
    n_kopieren(k->verbindung, sizeof k->verbindung, "still");
    nk_journal(k, "system", ersatz ? "Quelle der Werte: Regelrechner (STM32) statt Display-Leitung"
                                   : "Quelle der Werte: eigene Software auf der Originalplatine");
}

void n_kern_quelle_setzen(n_kern_t *k, n_regel_t *r, const n_sendeweg_t *weg)
{
    const bool wechsel = k->rg != r, eigen = r != NULL;
    if (wechsel) na_alle_scheitern(k, "Software der Maschine gewechselt");   // noch über den bisherigen Sendeweg
    if (weg) k->pf.sendeweg = *weg;
    else memset(&k->pf.sendeweg, 0, sizeof k->pf.sendeweg);
    // Über Neustarts Gemerktes der anderen Software: normale Sollwerte (Standby in Stufen) und die Wörter, die die
    // Originalsoftware nur beim Start schreibt. Geprüft wird gegen den gespeicherten Stand, nicht gegen „vorhin“: Sonst
    // gingen die Sollwerte bei jedem Neustart von N verloren, weil N danach immer erst neu erkennt.
    if (k->quelle_eigen != eigen) {
        k->quelle_eigen = eigen;
        nau_normal_vergessen(k);
        memset(k->gs_da, 0, sizeof k->gs_da);
        k->gs_geaendert_ms = N_KEINE;
    }
    if (!wechsel) return;
    nk_messwerte_vergessen(k);
    n_kern_regel_anbinden(k, r);
    if (!r) nk_journal(k, "system", "Quelle der Werte: Originalsoftware (Display-Leitung)");
    nl_quelle_gewechselt(&k->l);
    nau_leerlauf_neustart(k);
    nk_neu_bauen(k);
}

int n_kern_platine_wahl(const n_kern_t *k) { return nsw_wahl_aus_text(nk_regel_text(k, "platine.software", "auto")); }

bool n_kern_bluetooth_aus(const n_kern_t *k) { return strcmp(nk_regel_text(k, "funk.bluetooth", "bedarf"), "aus") == 0; }

bool n_kern_neustart_leise(n_kern_t *k, const char *text)
{
    bool standby, oben;
    if (n_kern_belegt(k) || n_waage_bezug(k)) return false;
    // Ohne gültigen Status der Hauptplatine nicht: Ob jemand bezieht, ist dann unbekannt
    if (k->rg && (!n_kern_hebel(k, &standby, &oben) || oben || k->rg->status.zustand == RR_Z_BEZUG)) return false;
    const n_wert_t *b = &k->wert[RP_W_BEZUG_LAEUFT];   // Originalsoftware
    if (b->art == NW_BOOL && b->b) return false;
    nk_journal(k, "system", text);
    n_kern_daten_sichern(k);
    k->neustart = true;
    return true;
}

// ------------------------------------------------------------------ Werte
static n_wert_t temp(int16_t t)
{
    return t == RR_T_UNGUELTIG ? nw_null() : nw_zahl(t / 100.0);
}

// Fehler mit Sperre einer Heizung oder des Füllens, die den Zustand nicht auf FEHLER setzen (Spiegel von MASKE_KAFFEE_AUS,
// MASKE_DAMPF_AUS in firmware/regel/kern/rk_kern.c; dort nachziehen, wenn sich die Wächter ändern)
#define NRK_SPERR_MASKE                                                                                               \
    ((1u << RR_F_NTC_KAFFEE) | (1u << RR_F_NTC_DAMPF) | (1u << RR_F_UEBERTEMP_KAFFEE) | (1u << RR_F_UEBERTEMP_DAMPF) | \
     (1u << RR_F_KEIN_ANSTIEG_KAFFEE) | (1u << RR_F_KEIN_ANSTIEG_DAMPF) | (1u << RR_F_TROCKEN_KAFFEE) |               \
     (1u << RR_F_TROCKEN_DAMPF) | (1u << RR_F_FUELLZEIT) | (1u << RR_F_SONDE) | (1u << RR_F_STROM_MASCHINE))

// Der Fehler, bei dem man zuerst handeln muss: klebendes SSR, zu heiß, trocken (Rang wie or_merk_nr in or_einst.c), sonst der niedrigste
static int wichtigster(uint32_t maske)
{
    static const uint8_t rang[] = {RR_F_SSR_KLEBT_KAFFEE, RR_F_SSR_KLEBT_DAMPF, RR_F_UEBERTEMP_KAFFEE, RR_F_UEBERTEMP_DAMPF,
                                   RR_F_TROCKEN_KAFFEE, RR_F_TROCKEN_DAMPF};
    for (size_t i = 0; i < sizeof rang; i++)
        if (maske & (1u << rang[i])) return rang[i];
    for (int n = 1; n < 32; n++)
        if (maske & (1u << n)) return n;
    return 0;
}

void nrk_messwerte(n_kern_t *k)
{
    const n_regel_t *r = k->rg;
    const int64_t alter = n_regel_status_alter(r);
    const bool frisch = alter >= 0 && alter <= STATUS_GUELTIG_MS;
    const int64_t ms = k->ms - (alter > 0 ? alter : 0);
    const rr_status_t *s = &r->status;
    for (int i = 0; i < NRK_ABGEBILDET; i++) {
        if (!k->regel_wert[ABGEBILDET[i]]) continue;
        k->mess[ABGEBILDET[i]] = nw_null();
        k->mess_ms[ABGEBILDET[i]] = N_KEINE;
    }
    if (!frisch) return;
    k->letzter_rahmen_md_ms = ms;   // „Keine Daten“ zeigt die Uhrzeit des letzten STATUS wie beim Original die des letzten Rahmens

#define SETZE(id, wert, zeit)             \
    do {                                  \
        if (!k->regel_wert[id]) break;    \
        k->mess[id] = (wert);             \
        k->mess_ms[id] = (zeit);          \
    } while (0)

    const bool einrichtung_ruht = s->zustand == RR_Z_EINRICHTUNG && s->schritt == RR_ES_KEINER;
    SETZE(RP_W_MASCHINE_STANDBY, nw_bool(s->zustand == RR_Z_STANDBY || einrichtung_ruht), ms);
    SETZE(RP_W_ECO_AN, nw_bool(s->zustand == RR_Z_ECO), ms);
    SETZE(RP_W_KESSEL_KAFFEE_IST, temp(s->t_kaffee), ms);
    SETZE(RP_W_KESSEL_DAMPF_IST, temp(s->t_dampf), ms);
    SETZE(RP_W_KESSEL_KAFFEE_HEIZT, nw_bool(s->stell_kaffee > 0), ms);
    SETZE(RP_W_KESSEL_DAMPF_HEIZT, nw_bool(s->stell_dampf > 0), ms);
    SETZE(RP_W_BEZUG_LAEUFT, nw_bool(s->zustand == RR_Z_BEZUG), ms);
    SETZE(RP_W_BEZUG_DAUER_S, nw_zahl(s->bezug_ds / 10.0), ms);
    SETZE(RP_W_MASCHINE_WASSER_NIEDRIG, nw_bool((s->fehler_aktiv >> RR_F_WASSERMANGEL) & 1), ms);
    // Wasser im Gerät: nass oder F14; trocken nur mit scharfem Sensor, sonst unbekannt (Matter meldet dann nichts)
    const uint32_t gefahr = 1u << RR_F_UEBERTEMP_KAFFEE | 1u << RR_F_UEBERTEMP_DAMPF | 1u << RR_F_SSR_KLEBT_KAFFEE | 1u << RR_F_SSR_KLEBT_DAMPF;
    SETZE(RP_W_MASCHINE_GEFAHR, nw_bool(((s->fehler_aktiv | s->fehler_verriegelt) & gefahr) != 0), ms);
    if (s->leck == RR_S_NASS || s->leck == RR_S_TROCKEN) wert_binden(k, RP_W_MASCHINE_LECK);
    if (s->leck == RR_S_NASS || ((s->fehler_aktiv | s->fehler_verriegelt) >> RR_F_LECK & 1)) SETZE(RP_W_MASCHINE_LECK, nw_bool(true), ms);
    else if (s->leck == RR_S_TROCKEN) SETZE(RP_W_MASCHINE_LECK, nw_bool(false), ms);
    // Leistung aus dem Gesamtstrom (nur Anzeige und Energie; ungültiger Sensor: der Kern schätzt wie bisher aus „heizt“)
    if (s->strom_maschine_ma != RR_U16_UNGUELTIG) SETZE(RP_W_NETZ_LEISTUNG_W, nw_zahl(s->strom_maschine_ma / 1000.0 * 230.0), ms);
    const int nr = s->zustand == RR_Z_FEHLER ? wichtigster(s->fehler_verriegelt | s->fehler_aktiv) : wichtigster(s->fehler_verriegelt & NRK_SPERR_MASKE);
    SETZE(RP_W_FEHLER_NUMMER, nw_zahl(nr), ms);

    // Einstellungen: der Cache gilt, bis der STM32 etwas anderes meldet. Der STATUS-Sollwert ist der wirksame
    // (Eco eingerechnet) und würde die Bestätigung einer Absicht „Sollwert“ in Eco verfälschen.
    const nrg_einst_t *e;
    if ((e = n_regel_einst(r, RR_E_SOLL_KAFFEE))) SETZE(RP_W_KESSEL_KAFFEE_SOLL, nw_zahl(e->wert / 100.0), k->ms);
    else if (s->soll_kaffee != RR_T_UNGUELTIG) SETZE(RP_W_KESSEL_KAFFEE_SOLL, temp(s->soll_kaffee), ms);
    if ((e = n_regel_einst(r, RR_E_SOLL_DAMPF))) SETZE(RP_W_KESSEL_DAMPF_SOLL, nw_zahl(e->wert / 100.0), k->ms);
    else if (s->soll_dampf != RR_T_UNGUELTIG) SETZE(RP_W_KESSEL_DAMPF_SOLL, temp(s->soll_dampf), ms);
    if ((e = n_regel_einst(r, RR_E_DAMPF_AN))) SETZE(RP_W_KESSEL_DAMPF_AN, nw_bool(e->wert != 0), k->ms);
    if ((e = n_regel_einst(r, RR_E_ECO_AN))) SETZE(RP_W_ECO_EINSTELLUNG, nw_bool(e->wert != 0), k->ms);
#undef SETZE
}

// Verbindung für den Zustandsautomaten: still (kein frischer STATUS), start (Selbsttest), sonst ok
const char *nrk_verbindung(const n_kern_t *k)
{
    const n_regel_t *r = k->rg;
    const int64_t alter = n_regel_status_alter(r);
    if (alter < 0 || alter > STATUS_GUELTIG_MS) return "still";
    if (r->status.zustand == RR_Z_START || r->status.zustand == RR_Z_SELBSTTEST) return "start";
    return "ok";
}

// ------------------------------------------------------------------ Takt: Ereignisse, Ergebnisse, Uhr
static void ereignis_journal(n_kern_t *k, const nrg_ereignis_t *z)
{
    char t[200];
    const rr_ereignis_t *e = &z->e;
    const char *art = "regel";
    switch (e->art) {
    case RR_EV_ZUSTAND:
        snprintf(t, sizeof t, "Regelrechner: Zustand %s → %s", rr_zustand_text(e->b), rr_zustand_text(e->a));
        break;
    case RR_EV_FEHLER:
        art = "fehler";
        snprintf(t, sizeof t, "Regelrechner: Fehler %d (%s) %s", (int)e->a, rr_fehler_text((int)e->a),
                 e->b ? "gesetzt" : "quittiert");
        break;
    case RR_EV_BEZUG_START: snprintf(t, sizeof t, "Regelrechner: Bezug begonnen"); break;
    case RR_EV_BEZUG_ENDE:
        snprintf(t, sizeof t, "Regelrechner: Bezug beendet, %.1f s, %.1f ml, %.2f g", e->a / 10.0, e->b / 10.0, e->c / 100.0);
        break;
    case RR_EV_FUELLEN: snprintf(t, sizeof t, "Regelrechner: Dampfkessel gefüllt in %.1f s", e->a / 1000.0); break;
    case RR_EV_EINRICHTUNG:
        snprintf(t, sizeof t, "Regelrechner: Einrichtung %s: %s, Wert %d", rr_schritt_text((int)e->a),
                 n_regel_ergebnis_text((int)e->b), (int)e->c);
        break;
    case RR_EV_ABSTIMMUNG:
        snprintf(t, sizeof t, "Regelrechner: Abstimmung %s: Kp %.3f, Ki %.3f", e->a == 0 ? "Kaffee" : "Dampf", e->b / 1000.0,
                 e->c / 1000.0);
        break;
    default: snprintf(t, sizeof t, "Regelrechner: Ereignis %d", e->art); break;
    }
    nk_journal(k, art, t);
}

// Ortszeit für das Display am Mainboard (RR_B_ORTSZEIT): nur an die eigene Software der Originalplatine. Nicht an
// n_regel_bereit gebunden, die Uhr soll nicht auf das Einlesen aller Einstellungen warten. Im Zustand START lehnt der
// Regelkern Befehle ab.
static void ortszeit_schritt(n_kern_t *k, int64_t ms)
{
    n_regel_t *r = k->rg;
    if (n_regel_geraet(r) != RR_G_ORIGINALPLATINE || !r->hallo_da || !n_regel_verbunden(r) || !r->status_da ||
        r->status.zustand == RR_Z_START || ms < NSP_UHR_AB_MS)
        return;
    if (k->regel_oz_job) {
        const nrg_job_t *j = n_regel_job(r, k->regel_oz_job);
        if (j && j->stand != NRG_J_FERTIG) return;
        k->regel_oz_job = 0;
        if (j && j->ergebnis == RR_UNBEKANNT) k->regel_oz_stumm = true;
        else if (!j || j->ergebnis != RR_OK) k->regel_oz_ab_ms = ms + ORTSZEIT_NOCHMAL_MS;
        else k->regel_oz_ok_ms = ms;
    }
    if (k->regel_oz_stumm) return;
    const long versatz = nz_versatz_s(ms);
    // „zu weit in der Zukunft“: Die Uhr von N wurde zurückgestellt
    bool faellig = k->regel_oz_ab_ms == N_KEINE || ms >= k->regel_oz_ab_ms || k->regel_oz_ab_ms - ms > ZEIT_ALLE_MS;
    // Angenommen, aber am Display steht keine Uhr (Chip neu gestartet, Display gerade erst angesteckt)
    if (!(r->status.flags & RR_FL_UHR) && k->regel_oz_ok_ms != N_KEINE && ms - k->regel_oz_ok_ms >= ORTSZEIT_FEHLT_MS) faellig = true;
    if (!faellig && versatz == k->regel_oz_versatz_s) return;
    k->regel_oz_job = n_regel_befehl(r, RR_B_ORTSZEIT, (int32_t)(ms / 1000 + versatz), 0);
    if (!k->regel_oz_job) return;   // Auftragstabelle voll: nächster Schritt
    k->regel_oz_ok_ms = N_KEINE;
    k->regel_oz_versatz_s = versatz;
    k->regel_oz_ab_ms = ms + ZEIT_ALLE_MS;
}

// Am Display des Mainboards bedient (n_regel.h, fremd): zählt wie eine Berührung am eigenen Display
static void fremde_bedienung(n_kern_t *k)
{
    n_regel_t *r = k->rg;
    if (!r->fremd) return;
    static const struct { uint8_t bit; uint16_t schluessel; } SOLL[2] = {{NRG_B_SOLL_KAFFEE, RR_E_SOLL_KAFFEE},
                                                                         {NRG_B_SOLL_DAMPF, RR_E_SOLL_DAMPF}};
    for (int i = 0; i < 2; i++) {
        const nrg_einst_t *e = n_regel_einst(r, SOLL[i].schluessel);
        if (e && (r->fremd >> SOLL[i].bit & 1)) nau_normal_setzen(k, i, e->wert / 100.0);
    }
    r->fremd = 0;
    nau_lokal_melden(k);
}

// Warum die Platine nicht zu gebrauchen ist: einmal ins Logbuch, wenn es beginnt. „still“ schreibt schon n_logik
static void lage_journal(n_kern_t *k)
{
    const nrg_lage_t lage = n_regel_lage(k->rg);
    if (lage == k->regel_lage) return;
    k->regel_lage = (uint8_t)lage;
    if (lage == NRG_L_LADER) nk_journal(k, "regel", "Platine steht im Lader: Ihr Programm läuft nicht, alle Lasten sind aus");
    else if (lage == NRG_L_EINSEITIG) nk_journal(k, "regel", "Platine antwortet nicht: Ihre Werte kommen an, sie hört den ESP nicht");
    else if (lage == NRG_L_VERSION) nk_journal(k, "regel", "Platine spricht eine andere Version des Protokolls");
}

void nrk_schritt(n_kern_t *k, int64_t ms)
{
    n_regel_t *r = k->rg;
    // Neues HALLO_ANTWORT: Version und Reset-Ursache ins Journal
    if (r->hallo_antworten != k->regel_hallo_gesehen) {
        k->regel_hallo_gesehen = r->hallo_antworten;
        static const char *const URSACHE[] = {"?", "Netz ein", "Reset-Pin", "Watchdog", "Software", "Unterspannung"};
        char t[160];
        snprintf(t, sizeof t, "Regelrechner verbunden: Firmware %u.%u, Abbild-CRC %08x, Start durch %s",
                 (unsigned)(r->hallo.fw_version >> 8), (unsigned)(r->hallo.fw_version & 0xFF), (unsigned)r->hallo.bild_crc,
                 r->hallo.reset_ursache < 6 ? URSACHE[r->hallo.reset_ursache] : "?");
        nk_journal(k, "regel", t);
        ortszeit_neu(k);
    }
    fremde_bedienung(k);
    lage_journal(k);
    // EREIGNISse
    if (r->ereignis_n != k->regel_ereignis_gesehen) {
        uint32_t von = k->regel_ereignis_gesehen + 1;
        if (r->ereignis_n - k->regel_ereignis_gesehen > NRG_EREIGNISSE) {
            char t[80];
            snprintf(t, sizeof t, "Regelrechner: %u Ereignisse verpasst",
                     (unsigned)(r->ereignis_n - k->regel_ereignis_gesehen - NRG_EREIGNISSE));
            nk_journal(k, "regel", t);
            von = r->ereignis_n - NRG_EREIGNISSE + 1;
        }
        for (uint32_t n = von; n <= r->ereignis_n; n++) {
            const nrg_ereignis_t *z = n_regel_ereignis(r, n);
            if (z) ereignis_journal(k, z);
        }
        k->regel_ereignis_gesehen = r->ereignis_n;
    }
    // Ablehnung oder Zeitüberschreitung eines Auftrags, der zu einer Absicht gehört: ins Journal
    for (int i = 0; i < NRG_JOBS; i++) {
        nrg_job_t *j = &r->job[i];
        if (!j->id || j->stand != NRG_J_FERTIG || j->gemeldet) continue;
        j->gemeldet = true;
        if (!j->absicht && j->ergebnis != RR_OK) nei_abgelehnt(k, j);
        if (j->absicht && j->ergebnis != RR_OK) {
            char t[160];
            snprintf(t, sizeof t, "Regelrechner lehnt Absicht %u ab: %s", (unsigned)j->absicht, n_regel_ergebnis_text(j->ergebnis));
            nk_journal(k, "absicht", t);
            // Gesendet, nur ohne Antwort: Der Befehl kann angekommen sein, die Beobachtung entscheidet bis zur Frist.
            // Sonst wird er nie wirken, die Absicht endet sofort.
            if (j->ergebnis != NRG_E_ZEIT || !j->versuche) na_scheitern(k, (uint16_t)j->absicht, n_regel_ergebnis_text(j->ergebnis));
        }
    }
    ndg_schritt(k, ms);
    nei_schritt(k);
    // Uhr: erst mit gestellter Uhr, dann alle 10 min (Ereignisse und Laufzeitzähler des STM32 tragen Zeit)
    if (ms >= NSP_UHR_AB_MS && n_regel_verbunden(r) && n_regel_bereit(r) &&
        (k->regel_zeit_ms == N_KEINE || ms - k->regel_zeit_ms >= ZEIT_ALLE_MS || ms < k->regel_zeit_ms)) {
        if (n_regel_befehl(r, RR_B_ZEIT, (int32_t)(ms / 1000), 0)) k->regel_zeit_ms = ms;
    }
    ortszeit_schritt(k, ms);
}

// ------------------------------------------------------------------ Sendeweg: Absichten → STM32
bool nrk_sendeweg(void *ctx, const n_sendeauftrag_t *a)
{
    n_regel_t *r = (n_regel_t *)ctx;
    uint32_t j = 0;
    switch (a->absicht) {
    case RP_A_EIN: j = n_regel_befehl(r, RR_B_EIN, 0, a->id); break;
    case RP_A_STANDBY: j = n_regel_befehl(r, RR_B_STANDBY, 0, a->id); break;
    case RP_A_ECO: j = n_regel_einst_schreiben(r, RR_E_ECO_AN, a->wert != 0, a->id); break;
    case RP_A_DAMPFKESSEL: j = n_regel_einst_schreiben(r, RR_E_DAMPF_AN, a->wert != 0, a->id); break;
    case RP_A_SOLL_KAFFEE: j = n_regel_einst_schreiben(r, RR_E_SOLL_KAFFEE, (int32_t)(a->wert * 100.0 + (a->wert < 0 ? -0.5 : 0.5)), a->id); break;
    case RP_A_SOLL_DAMPF: j = n_regel_einst_schreiben(r, RR_E_SOLL_DAMPF, (int32_t)(a->wert * 100.0 + (a->wert < 0 ? -0.5 : 0.5)), a->id); break;
    default: return false;
    }
    return j != 0;
}

// ------------------------------------------------------------------ JSON
static const char *const AUSGANG_NAME[RR_A_ANZAHL] = {"pumpe",      "fuellventil", "festwasser",  "tankventil",
                                                      "ssr_kaffee", "ssr_dampf",   "lebenszeichen", "status_led"};
// Bit 4 "strom": Gesamtstromsensor U14 plausibel (RR_I_STROM)
static const char *const EINGANG_NAME[5] = {"hebel", "fuse_ext", "fuse_licht", "freigabe", "strom"};
// Netzseite (rr_status_t.netz, RR_N_*): Netzschalter, Hauptrelais Soll/Ist (Rücklesen), Lasten freigegeben
static const char *const NETZ_NAME[4] = {"schalter", "hauptrelais_soll", "hauptrelais_ist", "lasten_frei"};

const char *nrk_ausgang_name(int i) { return i >= 0 && i < RR_A_ANZAHL ? AUSGANG_NAME[i] : "?"; }

static const char *sonde_text(int s)
{
    switch (s) {
    case RR_S_TROCKEN: return "trocken";
    case RR_S_NASS: return "nass";
    case RR_S_UNBEKANNT: return "unbekannt";
    case RR_S_AUS: return "aus";
    default: return "?";
    }
}

static void temp_json(n_json_t *j, const char *key, int16_t t)
{
    nj_key(j, key);
    if (t == RR_T_UNGUELTIG) nj_null(j);
    else nj_rund(j, t / 100.0, 2);
}

static void u16_json(n_json_t *j, const char *key, uint16_t v)
{
    nj_key(j, key);
    if (v == RR_U16_UNGUELTIG) nj_null(j);
    else nj_int(j, v);
}

static void fehler_liste_json(n_json_t *j, const rr_status_t *s)
{
    nj_arr(j);
    const uint32_t alle = s->fehler_aktiv | s->fehler_verriegelt;
    for (int n = 1; n < RR_F_ANZAHL; n++) {
        if (!(alle & (1u << n))) continue;
        nj_obj(j);
        nj_ki(j, "nr", n);
        nj_ks(j, "text", rr_fehler_text(n));
        nj_kb(j, "aktiv", (s->fehler_aktiv >> n) & 1);
        nj_kb(j, "verriegelt", (s->fehler_verriegelt >> n) & 1);
        nj_obj_ende(j);
    }
    nj_arr_ende(j);
}

// Alle Felder des letzten STATUS, wie sie der STM32 schickt (nur die Einheiten sind benannt), mit Texten
void nrk_status_roh_json(const n_regel_t *r, n_json_t *j)
{
    const rr_status_t *s = &r->status;
    nj_obj(j);
    nj_kb(j, "da", r->status_da);
    nj_ki(j, "alter_ms", n_regel_status_alter(r));
    nj_ki(j, "anzahl", r->status_n);
    if (r->status_da) {
        nj_ki(j, "laufzeit_ms", s->laufzeit_ms);
        nj_ki(j, "zustand", s->zustand);
        nj_ks(j, "zustand_text", rr_zustand_text(s->zustand));
        nj_ki(j, "schritt", s->schritt);
        nj_ks(j, "schritt_text", rr_schritt_text(s->schritt));
        nj_ki(j, "flags", s->flags);
        nj_ki(j, "fehler_aktiv", s->fehler_aktiv);
        nj_ki(j, "fehler_verriegelt", s->fehler_verriegelt);
        temp_json(j, "t_kaffee", s->t_kaffee);
        temp_json(j, "t_dampf", s->t_dampf);
        temp_json(j, "t_ntc3", s->t_ntc3);
        temp_json(j, "t_platine", s->t_platine);
        temp_json(j, "soll_kaffee", s->soll_kaffee);
        temp_json(j, "soll_dampf", s->soll_dampf);
        nj_ki(j, "stell_kaffee", s->stell_kaffee);
        nj_ki(j, "stell_dampf", s->stell_dampf);
        nj_ki(j, "ausgaenge", s->ausgaenge);
        nj_ki(j, "eingaenge", s->eingaenge);
        nj_ki(j, "netz", s->netz);
        nj_ks(j, "sonde_kessel", sonde_text(s->sonde_kessel));
        nj_ks(j, "sonde_tank", sonde_text(s->sonde_tank));
        nj_ks(j, "leck", sonde_text(s->leck));
        nj_key(j, "druck_mbar");
        nj_arr(j);
        for (int i = 0; i < 3; i++) {
            if (s->druck[i] == RR_T_UNGUELTIG) nj_null(j);
            else nj_int(j, s->druck[i]);
        }
        nj_arr_ende(j);
        u16_json(j, "strom_maschine_ma", s->strom_maschine_ma);   // Gesamtstrom der Maschine (U14)
        nj_ki(j, "bezug_ds", s->bezug_ds);
        nj_ki(j, "bezug_ml10", s->bezug_ml10);
        nj_key(j, "waage_cg");
        if (s->waage_cg == INT32_MIN) nj_null(j);
        else nj_int(j, s->waage_cg);
        nj_ki(j, "v5_mv", s->v5_mv);
        nj_ki(j, "frei_mv", s->frei_mv);
        nj_ki(j, "pumpe_s", s->pumpe_s);
        nj_key(j, "pumpe_pwm");   // Steuerausgang Pumpe in %, null = PWM-Modus aus
        if (s->pumpe_pwm == 0xFF) nj_null(j);
        else nj_int(j, s->pumpe_pwm);
        nj_key(j, "fehler");
        fehler_liste_json(j, s);
    }
    nj_obj_ende(j);
}

void nrk_roh_json(const n_regel_t *r, n_json_t *j)
{
    const rr_roh_t *x = &r->roh;
    nj_obj(j);
    nj_kb(j, "da", r->roh_da);
    nj_ki(j, "alter_ms", r->roh_da && r->roh_ms >= 0 ? r->jetzt_ms - r->roh_ms : -1);
    if (r->roh_da) {
        nj_key(j, "r_ntc_ohm");   // 0 = kurz, 4294967295 = offen
        nj_arr(j);
        for (int i = 0; i < 3; i++) nj_int(j, x->r_ntc[i]);
        nj_arr_ende(j);
        nj_ki(j, "r_platine_ohm", x->r_platine);
        nj_key(j, "sonde_hub");   // 0,01 %, null = keine Messung (Kessel, Tank)
        nj_arr(j);
        for (int i = 0; i < 2; i++) {
            if (x->sonde_hub[i] == RR_U16_UNGUELTIG) nj_null(j);
            else nj_int(j, x->sonde_hub[i]);
        }
        nj_arr_ende(j);
        nj_ki(j, "leck_promille", x->leck_promille);
        nj_key(j, "druck_mv");
        nj_arr(j);
        for (int i = 0; i < 3; i++) nj_int(j, x->druck_mv[i]);
        nj_arr_ende(j);
        nj_ki(j, "vdda_mv", x->vdda_mv);
        nj_ki(j, "strom_ma", x->strom_ma);               // Gesamtstrom (U14), auch bei ungültigem Sensor
        nj_ki(j, "strom_mitte_mv", x->strom_mitte_mv);   // Nullpunkt am ADC-Pin (Soll V5/2 × 0,6 ≈ 1500 mV)
        nj_ki(j, "fluss_impulse", x->fluss_impulse);
        nj_ki(j, "hebel_roh", x->hebel_roh);
        nj_ki(j, "leck_roh", x->leck_roh);
        nj_ki(j, "es_phase", x->es_phase);
        nj_key(j, "waage_roh");
        if (x->waage_roh == INT32_MIN) nj_null(j);
        else nj_int(j, x->waage_roh);
        // PID-Anteile je Kessel in %, Selbstabstimmung (Fortschritt)
        static const char *const KESSEL[2] = {"kaffee", "dampf"};
        nj_key(j, "pid");
        nj_obj(j);
        for (int i = 0; i < 2; i++) {
            nj_key(j, KESSEL[i]);
            nj_obj(j);
            nj_key(j, "p");
            nj_rund(j, x->pid_p[i] / 10.0, 1);
            nj_key(j, "i");
            nj_rund(j, x->pid_i[i] / 10.0, 1);
            nj_key(j, "d");
            nj_rund(j, x->pid_d[i] / 10.0, 1);
            nj_key(j, "vor");
            nj_rund(j, x->pid_vor[i] / 10.0, 1);
            nj_obj_ende(j);
        }
        nj_obj_ende(j);
        nj_key(j, "abstimmung");
        nj_obj(j);
        nj_ks(j, "kessel", x->at_kessel == 1 ? "kaffee" : x->at_kessel == 2 ? "dampf" : NULL);
        nj_ki(j, "zyklus", x->at_zyklus);
        nj_ki(j, "zyklen", RR_AT_ZYKLEN);
        nj_key(j, "amplitude_k");
        nj_rund(j, x->at_amplitude / 100.0, 2);
        nj_key(j, "periode_s");
        nj_rund(j, x->at_periode / 10.0, 1);
        nj_ki(j, "rest_s", x->at_rest_s);
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
}

// Block „regel“ im Zustand und Antwort auf GET /api/v1/regel
void nrk_json(n_kern_t *k, n_json_t *j)
{
    const n_regel_t *r = k->rg;
    const rr_status_t *s = &r->status;
    nj_obj(j);
    nj_ks(j, "geraet", rr_geraet_text(n_regel_geraet(r)));   // welche Seiten der Oberfläche passen (web/regel.js, ersatzDa)
    nj_kb(j, "senden", !r->ohne_senden);
    nj_kb(j, "verbunden", n_regel_verbunden(r));
    nj_ks(j, "leitung", n_regel_lage_text(n_regel_lage(r)));
    nj_ks(j, "stufe", n_regel_stufe_text(r->stufe));
    nj_ki(j, "status_alter_ms", n_regel_status_alter(r));
    nj_kb(j, "einstellungen_komplett", n_regel_bereit(r));
    nj_ki(j, "einstellungen_gelesen", r->gelesen);
    nj_ki(j, "einstellungen_gesamt", RR_E_ANZAHL);
    nj_key(j, "stm32");
    nj_obj(j);
    nj_kb(j, "hallo", r->hallo_da);
    if (r->hallo_da) {
        char v[16];
        snprintf(v, sizeof v, "%u.%u", (unsigned)(r->hallo.fw_version >> 8), (unsigned)(r->hallo.fw_version & 0xFF));
        nj_ks(j, "firmware", v);
        nj_ki(j, "bild_crc", r->hallo.bild_crc);
        nj_ki(j, "reset_ursache", r->hallo.reset_ursache);
        nj_ki(j, "einstellungen_version", r->hallo.einst_version);
        nj_ki(j, "protokoll", r->hallo.protokoll);
    }
    nj_ki(j, "update_prozent", r->flash_prozent);
    nj_ks(j, "update_text", r->flash_text[0] ? r->flash_text : NULL);
    nj_obj_ende(j);
    nj_key(j, "zaehler");
    nj_obj(j);
    nj_ki(j, "rahmen_gut", r->emp.gut);
    nj_ki(j, "crc_fehler", r->emp.crc_fehler);
    nj_ki(j, "laengen_fehler", r->emp.laengen_fehler);
    nj_ki(j, "versions_fehler", r->emp.versions_fehler);
    nj_ki(j, "status", r->status_n);
    nj_ki(j, "hallos", r->hallos);
    nj_ki(j, "verluste", r->verluste);
    nj_ki(j, "antworten", r->antworten);
    nj_ki(j, "zeitueberschreitungen", r->zeitueberschreitungen);
    nj_ki(j, "fremde", r->fremde);
    nj_ki(j, "doppelte", r->doppelte);
    nj_obj_ende(j);
    if (!r->status_da) {
        nj_obj_ende(j);
        return;
    }
    nj_key(j, "zustand");
    nj_obj(j);
    nj_ki(j, "nr", s->zustand);
    nj_ks(j, "text", rr_zustand_text(s->zustand));
    nj_obj_ende(j);
    nj_key(j, "schritt");
    nj_obj(j);
    nj_ki(j, "nr", s->schritt);
    nj_ks(j, "text", rr_schritt_text(s->schritt));
    nj_obj_ende(j);
    nj_key(j, "flags");
    nj_obj(j);
    nj_kb(j, "kennlinie", s->flags & RR_FL_KENNLINIE);
    nj_kb(j, "einrichtung_offen", s->flags & RR_FL_EINRICHTUNG);
    nj_kb(j, "verbindung", s->flags & RR_FL_VERBINDUNG);
    nj_kb(j, "service", s->flags & RR_FL_SERVICE);
    nj_kb(j, "stromgrenze", s->flags & RR_FL_STROMGRENZE);
    nj_kb(j, "selbsttest_ok", s->flags & RR_FL_SELBSTTEST_OK);
    nj_obj_ende(j);
    if (n_regel_geraet(r) == RR_G_ORIGINALPLATINE) nei_json(k, j);
    nj_key(j, "temperatur");
    nj_obj(j);
    temp_json(j, "kaffee", s->t_kaffee);
    temp_json(j, "dampf", s->t_dampf);
    temp_json(j, "ntc3", s->t_ntc3);
    temp_json(j, "platine", s->t_platine);
    nj_obj_ende(j);
    nj_key(j, "soll_wirksam");
    nj_obj(j);
    temp_json(j, "kaffee", s->soll_kaffee);
    temp_json(j, "dampf", s->soll_dampf);
    nj_obj_ende(j);
    nj_key(j, "stell_prozent");
    nj_obj(j);
    nj_ki(j, "kaffee", s->stell_kaffee);
    nj_ki(j, "dampf", s->stell_dampf);
    nj_obj_ende(j);
    nj_key(j, "ausgaenge");
    nj_obj(j);
    for (int i = 0; i < RR_A_ANZAHL; i++) nj_kb(j, AUSGANG_NAME[i], (s->ausgaenge >> i) & 1);
    nj_obj_ende(j);
    nj_key(j, "eingaenge");
    nj_obj(j);
    for (int i = 0; i < 5; i++) nj_kb(j, EINGANG_NAME[i], (s->eingaenge >> i) & 1);
    nj_obj_ende(j);
    nj_key(j, "netz");
    nj_obj(j);
    for (int i = 0; i < 4; i++) nj_kb(j, NETZ_NAME[i], (s->netz >> i) & 1);
    nj_obj_ende(j);
    nj_key(j, "sonden");
    nj_obj(j);
    nj_ks(j, "kessel", sonde_text(s->sonde_kessel));
    nj_ks(j, "tank", sonde_text(s->sonde_tank));
    nj_ks(j, "leck", sonde_text(s->leck));
    nj_obj_ende(j);
    nj_key(j, "druck_mbar");
    nj_arr(j);
    for (int i = 0; i < 3; i++) {
        if (s->druck[i] == RR_T_UNGUELTIG) nj_null(j);
        else nj_int(j, s->druck[i]);
    }
    nj_arr_ende(j);
    nj_key(j, "strom_ma");
    nj_obj(j);
    u16_json(j, "maschine", s->strom_maschine_ma);   // Gesamtstrom (U14, ohne Netzteil PS1)
    nj_obj_ende(j);
    nj_key(j, "bezug");
    nj_obj(j);
    nj_key(j, "dauer_s");
    nj_rund(j, s->bezug_ds / 10.0, 1);
    nj_kb(j, "vorbrueht", n_regel_vorbrueht(r));
    nj_key(j, "ml");
    nj_rund(j, s->bezug_ml10 / 10.0, 1);
    nj_key(j, "gramm");
    if (s->waage_cg == INT32_MIN) nj_null(j);
    else nj_rund(j, s->waage_cg / 100.0, 2);
    nj_obj_ende(j);
    nj_ki(j, "v5_mv", s->v5_mv);
    nj_ki(j, "frei_mv", s->frei_mv);
    nj_ki(j, "pumpe_s", s->pumpe_s);
    nj_key(j, "pumpe_pwm");
    if (s->pumpe_pwm == 0xFF) nj_null(j);
    else nj_int(j, s->pumpe_pwm);
    nj_key(j, "waage");
    ndg_waage_json(k, j);
    nj_kb(j, "leck", ndg_leck(k));
    nj_key(j, "fehler");
    fehler_liste_json(j, s);
    nj_key(j, "abstimmung");   // Stand je Kessel und die Reglerwerte vor dem Start (Kp, Ki, Kd ×1000)
    nj_obj(j);
    for (int i = 0; i < 2; i++) {
        static const char *const STAND[] = {"keine", "laeuft", "fertig", "abgebrochen"};
        nj_key(j, i == 0 ? "kaffee" : "dampf");
        nj_obj(j);
        nj_ks(j, "stand", STAND[r->at_stand[i] & 3]);
        nj_key(j, "alt");
        if (r->at_alt_da[i]) {
            nj_arr(j);
            for (int x = 0; x < 3; x++) nj_int(j, r->at_alt[i][x]);
            nj_arr_ende(j);
        } else {
            nj_null(j);
        }
        nj_obj_ende(j);
    }
    nj_obj_ende(j);
    nj_obj_ende(j);
}
