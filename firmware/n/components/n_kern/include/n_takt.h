// Takt des Rocket-Chips gegen den Quarz des ESP. Plattformneutral.
//
// Der Chip läuft mit seinem internen Oszillator. Weicht der ab, stimmen Baudrate und alle Zeiten der eigenen Software nicht.
// N vergleicht laufzeit_ms aus dem STATUS (alle 100 ms) mit seiner eigenen Uhr (Quarz) und schlägt daraus die Einstellung
// takt_korrektur vor (0,1 %, wirkt ab dem nächsten Start des Chips). Geschrieben wird sie nur auf Befehl, nie von selbst.
//
// Vorsilbe ntk_, weil nt_ den Tastenfolgen gehört (n_tasten.h).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NTK_FENSTER_MS 10000       // je Fenster zählt die Probe mit der kürzesten Verzögerung
#define NTK_FENSTER 60             // so viele Fenster zurück wird gerechnet: 10 min, damit Erwärmung nicht verschleppt wird
#define NTK_VERLAESSLICH_S 120     // ab dieser Messdauer ist das Ergebnis zu gebrauchen (dazu die Streuung, siehe ntk_guete_t)
#define NTK_NOETIG_PROMILLE 3      // darunter nicht nachstellen: Eine Stufe im Chip sind im Mittel 0,17 %, sonst pendelt es
#define NTK_LUECKE_MS 5000         // so lange ohne STATUS: neu beginnen

typedef enum {
    NTK_G_KEINE = 0,               // noch nichts gemessen
    NTK_G_MISST,                   // vorläufig: zu kurz oder zu unruhig
    NTK_G_GUT,                     // verlässlich, der Vorschlag darf übernommen werden
} ntk_guete_t;

typedef struct {
    // Proben als Abweichung der beiden Uhren: Zeit des Chips minus Zeit von N seit Beginn der Messung, größter Wert je Fenster
    int32_t vor_ms[NTK_FENSTER];
    int32_t bei_ms[NTK_FENSTER];   // Zeit von N seit Beginn der Messung
    uint16_t n, naechstes;         // gefüllte Fenster, nächster Platz im Ring
    bool laeuft;
    int64_t beginn_ms;             // N-Uhr
    uint32_t beginn_chip;          // laufzeit_ms des Chips
    bool letzte_da;
    bool start_gesehen;            // der Chip ist gestartet, während N lief: Alles, was N geschrieben hat, ist bekannt
    int64_t letzte_ms;
    uint32_t letzte_chip;
    int64_t fenster_ab_ms;         // laufendes Fenster
    bool fenster_da;
    int32_t fenster_vor_ms, fenster_bei_ms;
    uint32_t neustarts;            // erkannte Neustarts des Chips seit ntk_init
    // Einstellung takt_korrektur
    bool korr_da;                  // seit dem letzten Start des Chips aus ihm gelesen
    int korr;                      // steht im Speicher des Chips
    int korr_wirkt;                // galt beim Start des Chips, damit ist gemessen
    bool korr_offen;               // geschrieben, aber der Chip ist seither nicht neu gestartet
    bool korr_aus;                 // der Chip rechnet ohne sie (verworfen, RR_DIAG)
} ntk_t;

typedef struct {
    ntk_guete_t guete;
    int gemessen_s;                // Dauer, aus der das Ergebnis stammt
    int abweichung_promille;       // > 0 = der Chip läuft zu schnell; 0 ohne Messung
    double abweichung;             // dasselbe in Promille, ungerundet
    double unsicherheit;           // Promille, 2 σ der Ausgleichsgeraden, mindestens die Ablesung
    int korrektur;                 // Einstellung im Chip (0, solange nicht gelesen)
    bool korrektur_bekannt;
    bool vorschlag_da;             // nur mit NTK_G_GUT, gelesener Einstellung und ohne offenen Neustart
    int vorschlag;                 // Wert für takt_korrektur, auf ihre Grenzen gestutzt; = korrektur, wenn nichts nötig ist
    bool noetig;                   // die Abweichung lohnt das Nachstellen (NTK_NOETIG_PROMILLE)
    bool ausserhalb;               // der Vorschlag stößt an die Grenzen der Einstellung
    bool neustart_offen;           // geschrieben, wirkt erst nach dem Neustart des Chips (nach einem Neustart von N auch: unklar,
                                   // ob die Einstellung schon wirkt; erst der Neustart des Chips klärt es)
    bool verworfen;                // der Chip rechnet gerade ohne die Einstellung
} ntk_ergebnis_t;

void ntk_init(ntk_t *t);
// Jeder gültige STATUS. ms = Uhr von N (monoton, Quarz). Neustart, Überlauf und Lücken erkennt die Funktion selbst.
void ntk_status(ntk_t *t, uint32_t laufzeit_ms, int64_t ms);
// Messung verwerfen und neu beginnen (die Einstellung bleibt bekannt)
void ntk_neu(ntk_t *t);
// Gelesener oder geschriebener Wert von takt_korrektur
void ntk_korrektur(ntk_t *t, int wert);
// Der Chip hat takt_korrektur verworfen (auf keiner Leitung kam damit ein gültiger Rahmen an) und rechnet bis zu seinem
// nächsten Start ohne sie
void ntk_verworfen(ntk_t *t, bool aus);

void ntk_ergebnis(const ntk_t *t, ntk_ergebnis_t *e);
// Kurzform: Abweichung in Promille, Messdauer in s (0 = noch nichts gemessen). gemessen_s darf NULL sein.
int ntk_abweichung_promille(const ntk_t *t, int *gemessen_s);

// Sprang die Laufzeit des Chips zurück (Neustart)? Der Überlauf nach 49,7 Tagen ist keiner
static inline bool ntk_neustart(uint32_t vor, uint32_t jetzt)
{
    return jetzt < vor && vor - jetzt > 1000 && !(vor > UINT32_MAX - 10000 && jetzt < 10000);
}

#ifdef __cplusplus
}
#endif
