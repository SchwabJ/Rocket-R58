// Großes Display an CN5 über den ESP bespielen: Rohbytes durch die Hauptplatine reichen (RR_ANZ_ROH, rr_protokoll.h „Roh-Modus“).
//
// Der ESP weiß nichts über den Inhalt. Rahmen, Aufträge und Rücklesen macht das Werkzeug am Mac (werkzeuge/display_update), eine Portion
// nach der anderen über POST /api/v1/platine/anzeige/roh (main/anzeige_roh.c). Alles hier läuft unter der Sperre des Kerns.
//
// Zwei Benutzer: das Werkzeug über das Netz und der ESP selbst beim Sprachwechsel (n_sprache.c, eigen = true). Wer den Modus hat, behält
// ihn: Der andere bekommt keine Portion und kann ihn auch nicht beenden.
//
// Mehrere Nachrichten dürfen unterwegs sein. Geht eine verloren, wird nichts nachgeschickt: Die Reihenfolge stimmte dann nicht mehr. Das
// Werkzeug sieht es an den fehlenden Quittungen des Displays und schickt die ganze Portion noch einmal.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct n_kern;
struct n_regel;
typedef struct ndp ndp_t;

#define NDP_FENSTER 4              // höchstens so viele Nachrichten ohne Quittung der Hauptplatine
#define NDP_QUITTUNG_MS 150        // danach gilt eine als verloren

typedef enum {
    NDP_OK = 0,
    NDP_KEINE_VERBINDUNG,          // Hauptplatine antwortet nicht
    NDP_ZU_ALT,                    // vor RR_ANZ_ROH_AB
    NDP_NICHT_STANDBY,             // auch, wenn sie einen Neustart vorhat
    NDP_FEHLER_AKTIV,              // F04, F05, F10, F11: „Netzstecker ziehen“ geht vor
    NDP_SPRACHE,                   // der ESP schreibt gerade selbst die Seiten einer anderen Sprache
} ndp_lage_t;

ndp_t *ndp_neu(struct n_kern *k, struct n_regel *r);      // NULL = kein Speicher oder kein Platz an der Leitung
// Neue Portion: Zähler auf null, Antworten des Displays ab jetzt nach rein (höchstens n Byte). rein muss bis ndp_portion_ende() gelten
ndp_lage_t ndp_portion(ndp_t *d, uint8_t *rein, size_t n, int fenster);
void ndp_portion_ende(ndp_t *d);
bool ndp_senden(ndp_t *d, const uint8_t *b, size_t n);    // 1 … RR_ANZ_ROH_MAX Byte. false = jetzt nicht, gleich noch einmal
bool ndp_fertig(ndp_t *d);                                // jede Nachricht quittiert oder verloren
ndp_lage_t ndp_lage(const ndp_t *d);                      // was die Hauptplatine seit ndp_portion() dagegen hatte
size_t ndp_gekommen(const ndp_t *d);                      // Byte vom Display in dieser Portion
int ndp_verloren(const ndp_t *d);                         // Nachrichten ohne RR_OK
bool ndp_beenden(ndp_t *d);                               // Modus aus, die Hauptplatine beschreibt das Display neu. false = nicht gesendet
// Nur für n_sprache.c. false = das Netz hat den Modus gerade. Dieselben Aufrufe wie oben, mit _eigen am Anfang einer Portion und am Ende
bool ndp_eigen(ndp_t *d, bool an);
bool ndp_ist_eigen(const ndp_t *d);
ndp_lage_t ndp_portion_eigen(ndp_t *d, uint8_t *rein, size_t n, int fenster);
bool ndp_beenden_eigen(ndp_t *d);                         // danach ndp_beendet() abwarten, erst dann nimmt die Hauptplatine wieder Befehle an
bool ndp_beendet(ndp_t *d);
// Alles, was das Netz ans Display schickt (vor dem Senden). So merkt n_sprache.c, welche Seiten das Werkzeug neu geschrieben hat
void ndp_mithoeren(ndp_t *d, void (*f)(void *ctx, const uint8_t *b, size_t n), void *ctx);
bool ndp_laeuft(const ndp_t *d);                          // der Modus ist an, d darf NULL sein
void ndp_wecken(ndp_t *d, void (*f)(void *ctx), void *ctx);   // gerufen bei jeder Quittung und Antwort, unter der Sperre
void ndp_frei(ndp_t *d);
const char *ndp_text(ndp_lage_t l);
