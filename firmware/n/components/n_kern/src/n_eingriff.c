// Was die eigene Software der Originalplatine von sich aus tut, gehört ins Journal und in den Zustand: Kontrollpause, Kontrollpuls,
// Startprobe, Höchstdauer eines Bezugs, gesperrte Pumpe, abgelehnte Aufträge ohne Absicht. Nur Beobachtung, keine Wirkung: kein
// Fehler, kein Ton, es wird nichts verriegelt oder gesendet.
//
// Die Hauptplatine meldet Pausen nicht selbst, sie werden aus dem STATUS erkannt (firmware/original/kern, or_waechter.c und
// or_regler.c):
//   Dampf    RR_FL_STROMGRENZE bei Stellgröße 0. Die Lastverteilung setzt das Flag auch, mit 0 % aber nur, wenn der Kaffeekessel
//            100 % braucht: Dann ist es mehrdeutig, eine Pause beginnt nicht und eine laufende endet nicht
//   Kaffee   kein Flag. Die Stellgröße fällt auf 0, die Temperatur liegt darauf unter dem Soll und steigt nicht
//   Puls     ab 1.12 kurze Pausen mit und ohne Flag, höchstens etwa 20 s. Sie werden nur gezählt
// Eine Pause dauert laut wirkung() mindestens 22 s, daher die Grenze PULS_MAX_MS.
#include <stdio.h>
#include <stdlib.h>

#include "n_intern.h"

#define FW_PULSE 0x010B        // ab dieser Version gibt es Kontrollpulse
#define PULS_MAX_MS 21000
#define PAUSE_DAMPF_MS 3000    // so lange steht das Flag, bevor es als Pause gilt
#define PAUSE_KAFFEE_MS 5000
#define PULS_MIN_DAMPF_MS 2000
#define PULS_MIN_KAFFEE_MS 3000
#define UNTER_SOLL 20          // 0,2 K: so weit unter dem Soll liegt der Kaffeekessel, bevor Stellgröße 0 eine Pause ist
#define STEIGT 10              // 0,1 K über dem Anfang: Er steigt, dann ist 0 % nur das Ende des Aufheizens
#define PROBE_T_KAFFEE 8000    // OR_T_PROBE
#define PROBE_ABSTAND 1000     // 10 K unter dem Dampf-Soll: kein gewöhnliches Halten
#define PROBE_MIN_MS 5000
#define NOCHMAL_MS 600000      // gleiche Meldung höchstens einmal je 10 min, der Rest wird gezählt
#define FRISCH_MS NRG_ENDE_STATUS_MS
#define VERDECKT_MS 1000       // so lange ohne sichere Aussage, dann zählt nur bis zum letzten Flag

enum { M_TANK, M_PUMPE, M_HEBEL, M_HOECHSTDAUER, M_AUFTRAG };   // ab M_AUFTRAG je Auftrag ein Platz
_Static_assert(M_AUFTRAG + NEI_AUFTRAEGE == NEI_MELDUNGEN, "NEI_MELDUNGEN in n_intern.h");
static const char *const NAME[2] = {"Kaffeeheizung", "Dampfheizung"};

static bool mit_pulsen(const n_kern_t *k) { return k->rg->hallo_da && k->rg->hallo.fw_version >= FW_PULSE; }

// 0,01 °C als „119,0“
static const char *grad(char *p, size_t n, int16_t t)
{
    const int z = (t + (t < 0 ? -5 : 5)) / 10;
    snprintf(p, n, "%s%d,%d", z < 0 ? "-" : "", abs(z) / 10, abs(z) % 10);
    return p;
}

static void eintrag(n_kern_t *k, const char *was, int64_t dauer_ms, const char *grund, int16_t von, int16_t bis, const char *nachsatz)
{
    char t[220], a[16], b[16];
    snprintf(t, sizeof t, "%s %d s%s, %s → %s °C%s", was, (int)((dauer_ms + 500) / 1000), grund, grad(a, sizeof a, von),
             grad(b, sizeof b, bis), nachsatz);
    nk_journal(k, "eingriff", t);
}

// Wiederholungen derselben Art zusammenfassen: die nächste Meldung nennt, wie oft es inzwischen war
static void melden(n_kern_t *k, int art, const char *text)
{
    nei_t *e = &k->eingriff;
    const int64_t jetzt = k->rg->jetzt_ms;
    if (e->gemeldet[art] && jetzt - e->gemeldet_ms[art] < NOCHMAL_MS) {
        e->unterdrueckt[art]++;
        return;
    }
    char t[220];
    if (e->unterdrueckt[art]) snprintf(t, sizeof t, "%s (außerdem %u × seit dem letzten Eintrag)", text, (unsigned)e->unterdrueckt[art]);
    else snprintf(t, sizeof t, "%s", text);
    nk_journal(k, "eingriff", t);
    e->gemeldet[art] = true;
    e->gemeldet_ms[art] = jetzt;
    e->unterdrueckt[art] = 0;
}

// ------------------------------------------------------------------ Pause und Puls, je Kessel
static void pause_ende(n_kern_t *k, int i, int64_t ende_ms, const char *nachsatz)
{
    nei_t *e = &k->eingriff;
    nei_lauf_t *l = &e->lauf[i];
    if (!l->laeuft) return;
    l->laeuft = false;
    // Brauchte der Kaffeekessel zuletzt 100 %, ist offen, ob die Pause noch lief: Diese Zeit zählt nicht
    if (l->hatte_flag && ende_ms - l->bis_ms > VERDECKT_MS) ende_ms = l->bis_ms;
    const int64_t dauer = ende_ms - l->ab_ms;
    if (l->sicher && (!mit_pulsen(k) || dauer > PULS_MAX_MS)) {
        e->pausen[i]++;
        eintrag(k, NAME[i], dauer, " pausiert (Fühlerkontrolle)", l->t_ab, l->t_tief, nachsatz);
    } else if (mit_pulsen(k) && dauer >= (i ? PULS_MIN_DAMPF_MS : PULS_MIN_KAFFEE_MS) && dauer <= PULS_MAX_MS && l->t_tief < l->soll && l->t_zuletzt <= l->t_ab + STEIGT) {
        e->pulse[i]++;
    }
}

static void pause_schritt(n_kern_t *k, int i, const rr_status_t *s, int64_t jetzt)
{
    nei_lauf_t *l = &k->eingriff.lauf[i];
    const int16_t t = i ? s->t_dampf : s->t_kaffee, soll = i ? s->soll_dampf : s->soll_kaffee;
    const uint8_t stell = i ? s->stell_dampf : s->stell_kaffee, vorher = l->stell_vor;
    l->stell_vor = stell;
    const bool an = (s->zustand == RR_Z_AUFHEIZEN || s->zustand == RR_Z_BEREIT || s->zustand == RR_Z_BEZUG || s->zustand == RR_Z_ECO) &&
                    !s->fehler_verriegelt && soll > 0 && t != RR_T_UNGUELTIG && (!i || s->sonde_kessel == RR_S_NASS);
    if (!an) {
        pause_ende(k, i, jetzt, "");
        l->stell_vor = 0;
        return;
    }
    if (stell) {
        pause_ende(k, i, jetzt, "");
        return;
    }
    const bool flag = i && (s->flags & RR_FL_STROMGRENZE);
    const bool verteilung = i && s->stell_kaffee >= 100;   // mehrdeutig
    if (!l->laeuft) {
        const bool faellt_weg = vorher > 0 && !verteilung && (!i || mit_pulsen(k)) && !(i && k->eingriff.probe.laeuft);
        if (!((flag && !verteilung) || faellt_weg)) return;
        *l = (nei_lauf_t){.laeuft = true, .ab_ms = jetzt, .bis_ms = jetzt, .t_ab = t, .t_tief = t, .t_zuletzt = t, .soll = soll};
    }
    l->t_zuletzt = t;
    if (verteilung) return;
    if (flag && !l->hatte_flag) {   // vorher war es eine gewöhnliche 0: Die Pause beginnt erst hier
        l->ab_ms = jetzt;
        l->t_ab = l->t_tief = t;
    }
    if (t < l->t_tief) l->t_tief = t;
    if (flag) {
        l->bis_ms = jetzt;
        l->hatte_flag = true;
        if (jetzt - l->ab_ms >= PAUSE_DAMPF_MS) l->sicher = true;
    } else if (l->hatte_flag) {
        pause_ende(k, i, l->bis_ms, "");   // die Pause ist vorbei, der Regler braucht nur gerade nichts
    } else if (!i && !l->sicher && jetzt - l->ab_ms >= PAUSE_KAFFEE_MS && t <= soll - UNTER_SOLL && t <= l->t_ab) {
        l->sicher = true;
    }
}

// ------------------------------------------------------------------ Startprobe (K4): zuerst heizt nur der Kaffeekessel
static void probe_ende(n_kern_t *k, int64_t ende_ms)
{
    nei_probe_t *p = &k->eingriff.probe;
    if (!p->laeuft) return;
    p->laeuft = false;
    if (ende_ms - p->ab_ms < PROBE_MIN_MS) return;
    p->getan = true;
    k->eingriff.startproben++;
    eintrag(k, "Startprobe", ende_ms - p->ab_ms,
            ": Zuerst heizte nur der Kaffeekessel (Prüfung, ob die Fühler vertauscht sind), Dampf", p->t_ab, p->t_zuletzt, "");
}

static void probe_schritt(n_kern_t *k, const rr_status_t *s, int64_t jetzt)
{
    nei_probe_t *p = &k->eingriff.probe;
    if (s->zustand == RR_Z_STANDBY) p->getan = false;
    if (s->stell_dampf) p->getan = true;   // nach dem ersten Heizen ist eine 0 keine Startprobe mehr
    const bool jetzt_probe = s->zustand == RR_Z_AUFHEIZEN && s->sonde_kessel == RR_S_NASS && !s->fehler_verriegelt &&
                             !(s->flags & RR_FL_STROMGRENZE) && s->stell_dampf == 0 && s->soll_dampf > 0 &&
                             s->t_dampf != RR_T_UNGUELTIG && s->t_kaffee != RR_T_UNGUELTIG && s->t_kaffee < PROBE_T_KAFFEE &&
                             s->t_dampf < s->soll_dampf - PROBE_ABSTAND;
    if (!p->laeuft) {
        if (!jetzt_probe || !s->stell_kaffee || p->getan) return;
        *p = (nei_probe_t){.laeuft = true, .ab_ms = jetzt, .t_ab = s->t_dampf, .t_zuletzt = s->t_dampf};
    } else if (!jetzt_probe) {
        probe_ende(k, jetzt);
    } else {
        p->t_zuletzt = s->t_dampf;
    }
}

// ------------------------------------------------------------------ Gesperrte Pumpe, Höchstdauer
static void pumpe_schritt(n_kern_t *k, const rr_status_t *s)
{
    nei_t *e = &k->eingriff;
    const uint32_t neu = s->fehler_aktiv & ~e->fehler_vor;
    e->fehler_vor = s->fehler_aktiv;
    const bool hebel = (s->eingaenge >> RR_I_HEBEL) & 1u;
    // Kein RR_EV_FEHLER: F19 und F25 verriegeln nicht. In der Fehlerliste stehen sie, hier auch im Journal
    if (neu >> RR_F_WASSERMANGEL & 1u) melden(k, M_TANK, "Tank leer: Pumpe gesperrt");
    if (neu >> RR_F_PUMPE_PAUSE & 1u) {
        if (hebel && s->zustand != RR_Z_BEZUG) melden(k, M_HEBEL, "Hebel steht oben ohne Bezug: Pumpe gesperrt");
        else melden(k, M_PUMPE, "Pumpenpause zur Schonung: Pumpe gesperrt");
    }
    const nrg_einst_t *max = n_regel_einst(k->rg, RR_E_BEZUG_MAX_S);
    // Die Höchstdauer läuft ab Hebel, bezug_ds erst ab dem Ende des Vorbrühens
    const nrg_einst_t *vm = n_regel_einst(k->rg, RR_E_VORBRUEHEN_MS), *vp = n_regel_einst(k->rg, RR_E_VORBRUEHEN_PAUSE);
    const int32_t vorbr_ds = n_regel_vorbr_an(k->rg) && vm && vp ? (vm->wert + vp->wert) / 100 : 0;
    if (e->zustand_vor == RR_Z_BEZUG && hebel && max && max->wert > 0 && s->bezug_ds + vorbr_ds + 5 >= max->wert * 10 &&
        (s->zustand == RR_Z_BEREIT || s->zustand == RR_Z_AUFHEIZEN)) {
        char t[120];
        snprintf(t, sizeof t, "Bezug nach %d s von der Hauptplatine beendet (Höchstdauer), Hebel noch oben", (int)max->wert);
        melden(k, M_HOECHSTDAUER, t);
    }
    e->zustand_vor = s->zustand;
}

// ------------------------------------------------------------------ Takt, Aufträge, JSON
static void alles_beenden(n_kern_t *k, const char *nachsatz)
{
    nei_t *e = &k->eingriff;
    for (int i = 0; i < 2; i++) pause_ende(k, i, e->frisch_ms, nachsatz);
    probe_ende(k, e->frisch_ms);
    e->lauf[0].stell_vor = e->lauf[1].stell_vor = 0;
    e->zustand_vor = RR_Z_START;
}

void nei_schritt(n_kern_t *k)
{
    const n_regel_t *r = k->rg;
    nei_t *e = &k->eingriff;
    if (n_regel_geraet(r) != RR_G_ORIGINALPLATINE || !r->status_da) return;
    const int64_t alter = n_regel_status_alter(r);
    if (alter < 0 || alter > FRISCH_MS) {   // die stumme Zeit zählt nicht als Dauer
        alles_beenden(k, ", Verbindung verloren");
        return;
    }
    e->frisch_ms = r->jetzt_ms - alter;
    probe_schritt(k, &r->status, r->jetzt_ms);
    for (int i = 0; i < 2; i++) pause_schritt(k, i, &r->status, r->jetzt_ms);
    pumpe_schritt(k, &r->status);
}

void nei_loesen(n_kern_t *k)
{
    if (k->rg) alles_beenden(k, ", Verbindung verloren");
}

static const char *befehl_text(int b)
{
    static const char *const TEXT[] = {
        [RR_B_EIN] = "Einschalten",          [RR_B_STANDBY] = "Standby",          [RR_B_ECO] = "Eco",
        [RR_B_QUITTIEREN] = "Quittieren",    [RR_B_SPUELEN] = "Rückspülen",       [RR_B_ENTKALKEN] = "Entkalken",
        [RR_B_ABBRUCH] = "Abbrechen",        [RR_B_EINRICHTUNG] = "Einrichtung",  [RR_B_EINGABE] = "Eingabe",
        [RR_B_SERVICE] = "Service",          [RR_B_AUSGANG] = "Ausgang schalten", [RR_B_TARA] = "Waage tarieren",
        [RR_B_ABSTIMMEN] = "Regler abstimmen", [RR_B_NEUSTART] = "Neustart",      [RR_B_WERKSEINSTELLUNG] = "Werkseinstellung",
    };
    return b >= 0 && b < (int)(sizeof TEXT / sizeof TEXT[0]) ? TEXT[b] : NULL;
}

void nei_abgelehnt(n_kern_t *k, const nrg_job_t *j)
{
    // Uhr, Kalender, Licht und Seiten lehnt die Platine im gewöhnlichen Ablauf ab, der ESP wiederholt sie selbst. Den Stopp bei
    // Zielgewicht meldet n_diag
    if (j->art == NRG_A_BEFEHL && (j->befehl == RR_B_ZEIT || j->befehl == RR_B_ORTSZEIT || j->befehl == RR_B_ANZEIGE_SEITE ||
                                   j->befehl == RR_B_ANZEIGE_KALENDER || j->befehl == RR_B_ANZEIGE_LICHT ||
                                   j->befehl == RR_B_ANZEIGE_SCHONER || j->befehl == RR_B_BEZUG_STOP))
        return;
    const bool befehl = j->art == NRG_A_BEFEHL;
    char was[48], t[160];
    if (befehl && befehl_text(j->befehl)) snprintf(was, sizeof was, "Befehl „%s“", befehl_text(j->befehl));
    else if (befehl) snprintf(was, sizeof was, "Befehl %u", (unsigned)j->befehl);
    else if (rr_einst_info(j->schluessel)) snprintf(was, sizeof was, "Einstellung „%s“", rr_einst_info(j->schluessel)->name);
    else snprintf(was, sizeof was, "Einstellung %u", (unsigned)j->schluessel);
    if (j->ergebnis == NRG_E_ZEIT) snprintf(t, sizeof t, "Hauptplatine: %s ohne Antwort", was);
    else snprintf(t, sizeof t, "Hauptplatine: %s abgelehnt (%s)", was, n_regel_ergebnis_text(j->ergebnis));
    // Zusammengefasst wird nur derselbe Auftrag mit demselben Ergebnis. Sind alle Plätze belegt, weicht der älteste
    const uint32_t kennung = (uint32_t)befehl << 24 | (uint32_t)(befehl ? j->befehl : j->schluessel) << 8 | (uint8_t)j->ergebnis;
    nei_t *e = &k->eingriff;
    int platz = 0;
    for (int i = 0; i < NEI_AUFTRAEGE; i++) {
        if (e->auftrag[i] == kennung) {
            platz = i;
            break;
        }
        if (e->gemeldet_ms[M_AUFTRAG + i] < e->gemeldet_ms[M_AUFTRAG + platz]) platz = i;
    }
    if (e->auftrag[platz] != kennung) {
        e->auftrag[platz] = kennung;
        e->gemeldet[M_AUFTRAG + platz] = false;
        e->unterdrueckt[M_AUFTRAG + platz] = 0;
    }
    melden(k, M_AUFTRAG + platz, t);
}

static void je_kessel(n_json_t *j, const char *key, uint32_t kaffee, uint32_t dampf)
{
    nj_key(j, key);
    nj_obj(j);
    nj_ki(j, "kaffee", kaffee);
    nj_ki(j, "dampf", dampf);
    nj_obj_ende(j);
}

// regel.eingriffe im Zustand: „pause“ = was gerade pausiert, dazu die Zähler seit dem Start des ESP
void nei_json(const n_kern_t *k, n_json_t *j)
{
    const nei_t *e = &k->eingriff;
    nj_key(j, "eingriffe");
    nj_obj(j);
    nj_key(j, "pause");
    nj_obj(j);
    for (int i = 0; i < 2; i++) {
        const nei_lauf_t *l = &e->lauf[i];
        const int64_t stand = l->hatte_flag ? l->bis_ms : k->rg->jetzt_ms;
        nj_kb(j, i ? "dampf" : "kaffee", l->laeuft && l->sicher && k->rg->jetzt_ms - stand <= VERDECKT_MS &&
                                             (!mit_pulsen(k) || stand - l->ab_ms > PULS_MAX_MS));
    }
    nj_obj_ende(j);
    je_kessel(j, "pausen", e->pausen[0], e->pausen[1]);
    je_kessel(j, "pulse", e->pulse[0], e->pulse[1]);
    nj_ki(j, "startproben", e->startproben);
    nj_obj_ende(j);
}
