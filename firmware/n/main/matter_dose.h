// Matter-Steckdose der Mühle: N ist dafür selbst Controller, mit eigener Fabric neben seiner Rolle als Gerät (matter_dose.cpp)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MDO_OK = 0,
    MDO_CODE,             // kein gültiger Kopplungscode
    MDO_NICHT_GEFUNDEN,   // kein Gerät im Kopplungsmodus, zu dem der Code gehört
    MDO_ABGELEHNT,        // gefunden, aber der Code stimmt nicht (mehr)
    MDO_VOLL,             // das Gerät nimmt keine weitere Steuerung an
    MDO_KEINE_DOSE,       // gekoppelt, hat aber nichts zum Schalten
    MDO_NETZ,             // nicht erreicht oder mitten in der Kopplung weg
    MDO_SPEICHER,
    MDO_LAEUFT,           // schon eine Kopplung im Gang
    MDO_NICHT_GEKOPPELT
} mdo_ergebnis_t;

typedef enum { MDO_S_AUS = 0, MDO_S_SUCHT, MDO_S_PRUEFT, MDO_S_TRAEGT_EIN, MDO_S_VERBINDET, MDO_S_FERTIG, MDO_S_FEHLER } mdo_schritt_t;

typedef struct {
    mdo_schritt_t schritt;
    mdo_ergebnis_t ergebnis;   // bei MDO_S_FEHLER
    char name[40];             // wie sich das Gerät nennt, „“ = keiner
    char kennung[40];          // Fabric und Knoten, „“ = nicht gekoppelt
} mdo_stand_t;

// Alle Aufrufe aus einer eigenen Aufgabe, nie unter der Kern-Sperre: Sie warten auf den Matter-Faden
bool mdo_gekoppelt(void);
mdo_ergebnis_t mdo_koppeln(const char *code);   // stößt nur an, der Code wird weder geloggt noch gespeichert. Weiter mit mdo_stand
void mdo_abbrechen(void);
void mdo_stand(mdo_stand_t *s);
mdo_ergebnis_t mdo_ausfuehren(int an, bool *ist, uint32_t frist_ms);   // an < 0 = lesen
void mdo_entfernen(uint32_t frist_ms);          // meldet sich bei der Dose ab, soweit erreichbar, und löscht die eigene Fabric

#ifdef __cplusplus
}
#endif
