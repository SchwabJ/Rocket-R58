# Schnittstellen: N-API, Ereignisse, Display-Leitung

> Grundlage für die Schnittstellen, nicht vollständig. Maßgeblich sind `protokoll/protokoll.yaml` und `firmware/n/main/web.c`. Die Abschnitte zum Display „D“ beschreiben ein Gerät, das nicht gebaut wurde.

Verbindlich für Simulator (`werkzeuge/simulator/`), Web-Oberfläche (`firmware/n/web/`), das große Display (`firmware/dwin/`) und später die Firmware von N.

Die Bedeutung aller Werte steht in **`protokoll/protokoll.yaml`** (das Datenprotokoll). Dieses Dokument beschreibt nur, **wie** die Werte transportiert werden. Kein Teil darf Labels, Einheiten, Status oder Verfügbarkeit fest einbauen. Alles kommt aus dem Protokoll (`/api/v1/vertrag`, `protokoll.h`) oder aus dem Zustand zur Laufzeit.

## 1. Rollen und Adressen

| Teil | Rolle | Adresse (Simulator auf dem Mac) |
|---|---|---|
| **N** | WLAN, Web, Zeit, Daten, Regeln, Absichten. Später ESP32-S3 in der Box | HTTP `http://127.0.0.1:8058` |
| **D** | eigenes Display (ESP32-S3 + LVGL, Stufe 4). Kein WLAN, keine Sicherheitslogik | Display-Leitung TCP `127.0.0.1:7658` |
| **B** | Leitungs-ESP an der DGUS-Leitung. Spricht nur mit N | (im Simulator Teil des Modells) |
| **Web** | statische Seiten, von N ausgeliefert | `http://127.0.0.1:8058/` |

Auf dem echten Gerät läuft die Display-Leitung über UART (921600 8N1, Stecker D). Inhalt und Rahmen sind identisch, nur der Transport ist anders.

## 2. Der Zustand (`GET /api/v1/zustand`)

Ein Objekt mit allem, was eine Oberfläche zum Zeichnen braucht. N verschickt es auch über SSE (§4) und an das Display (§5). **Dasselbe Objekt überall.**

```json
{
  "link": 1,
  "vertrag": {"stand": "2026-12-07", "art": "echt"},
  "ms": 1765143665120,
  "zeit": "2026-12-07T22:41:05+01:00",
  "stufe": "1a",
  "verbindung": {
    "maschine": "ok",
    "alter_ms": 140,
    "quelle": "simulator",
    "rahmen_s": 12.4,
    "crc_fehler": 0,
    "senden": true
  },
  "werte": {
    "maschine.zustand":     {"wert": "aufheizen", "status": "wahrscheinlich", "herkunft": "abgeleitet", "ms": 1765143665000},
    "kessel.kaffee.ist":    {"wert": 74,   "status": "wahrscheinlich", "herkunft": "gemessen",   "ms": 1765143665000},
    "kessel.kaffee.soll":   {"wert": 96,   "status": "wahrscheinlich", "herkunft": "gemessen",   "ms": 1765143402000},
    "kessel.kaffee.heizt":  {"wert": null, "status": "offen",          "herkunft": null,         "ms": null},
    "bereitschaft.rest_s":  {"wert": 612,  "status": "wahrscheinlich", "herkunft": "geschaetzt", "ms": 1765143665000},
    "bezug.dauer_s":        {"wert": null, "status": "hypothese",      "herkunft": "gemessen",   "ms": 1765143665000, "roh": 0},
    "netz.leistung_w":      {"wert": null, "status": "geplant",        "herkunft": "gemessen",   "ms": null},
    "maschine.uhr":         {"wert": "2026-12-07T23:36:00", "status": "belegt", "herkunft": "abgeleitet", "ms": 1765143660000}
  },
  "absichten": {
    "ein":         {"verfuegbar": false, "grund": "ab Stufe 1b (Box: Ein, Aus, Standby, auch über Matter)", "quellen": ["lokal", "web", "homekit", "matter", "zeitplan"]},
    "soll_kaffee": {"verfuegbar": false, "grund": "ab Stufe 3 (Komfort)", "quellen": ["lokal", "web"]},
    "sperre":      {"verfuegbar": true,  "grund": null, "quellen": ["lokal", "web"], "aktuell": false},
    "freigabe":    {"verfuegbar": false, "grund": "nur am Gerät, ab Stufe 1b", "quellen": ["lokal"]}
  },
  "laufend": [
    {"id": 17, "art": "sperre", "wert": true, "quelle": "web", "zustand": "ausstehend", "seit_ms": 1765143664800, "frist_ms": 1765143666800, "grund": null}
  ],
  "meldungen": [
    {"id": "uhr", "stufe": "hinweis", "text": "Uhr der Maschine geht 55 min vor", "seit_ms": 1765140000000}
  ],
  "shot_ziel": {
    "jetzt":   {"von_s": 25, "bis_s": 30, "zu_lang_ab_s": 35, "rezept_id": null},
    "letzter": {"von_s": 25, "bis_s": 30, "zu_lang_ab_s": 35, "rezept_id": null}
  },
  "sprache": "de",
  "sprache_display": "fertig",
  "matter": {"gekoppelt": true, "controller": 2}
}
```

Regeln:

- **`werte` enthält jeden Wert aus dem Protokoll, immer.** Auch unbekannte stehen drin, mit `"wert": null`. Eine Oberfläche erkennt so ohne Sonderfall, was es gibt.
- `status` und `herkunft` kommen zur Laufzeit von N aus dem geltenden Protokoll (echt oder demo). Oberflächen nehmen den Status **aus dem Zustand**, nicht aus ihrer eingebauten Kopie.
- `wert` ist `null`, wenn die Quelle fehlt (`offen`, `geplant` ohne Hardware), wenn noch nichts gemessen wurde **oder wenn der Status `hypothese` ist**. Bei `hypothese` steht der umgerechnete Rohwert zusätzlich in `roh`. Nur die Analyse zeigt ihn.
- `ms` = Zeitpunkt der letzten Messung oder Berechnung (Unix-Millisekunden, Uhr von N). Das Alter rechnet die Oberfläche mit `zustand.ms − wert.ms`, **nie mit der eigenen Uhr**.
- Typen: `float` → Zahl, `int` → ganze Zahl, `bool`, `enum` → Text aus `werte` des Protokolls, `datetime` → ISO-Text ohne Zone (Ortszeit der Maschine bzw. von N), `objekt` → JSON-Objekt.
- `verbindung.maschine`: `ok` (Rahmen kommen), `still` (N lebt, aber seit > 3 s keine Rahmen: Maschine aus oder Leitung weg), `start` (nur Startrahmen VP 1041).
- `verbindung.senden`: `false`, wenn diese Firmware der Maschine nichts senden darf (keine Sendefreigabe). Absichten an die Maschine sind dann nicht `verfuegbar` und werden sofort mit 409 und dem Grund „Senden an die Maschine ist nicht freigegeben“ abgelehnt (§7), auch Zeitplan, Automatik und Matter. Interne Absichten (Zeitplan an/aus, Abwesend, Pflege, Sperre) gehen weiter. Fehlt das Feld (ältere Firmware), gilt `true`.
- `absichten.<art>`: für jede Absicht aus dem Protokoll. `verfuegbar` gilt für **Fernquellen (web)**. Ist `lokal` die einzige Quelle, ist `verfuegbar` im Web immer `false` mit Grund „nur am Gerät“. Das Display bekommt über die Leitung denselben Zustand, aber mit `verfuegbar` aus Sicht von `lokal`. N rechnet beides, siehe §7. `aktuell` ist der Ist-Wert bei N-internen Schaltern.
- `laufend`: Absichten der letzten 60 s mit ihrem Fortschritt (§7).
- `meldungen`: Hinweise, Warnungen, Störungen, die eine Oberfläche oben anzeigt. `stufe` ∈ `hinweis | warnung | stoerung`.
- `shot_ziel`: das Shot-Ziel, das gilt. **Nur N rechnet es**, Web, DWIN und Display D lesen es hier und nehmen nie die Regeln selbst. `jetzt`: im Bezug das Ziel des laufenden Shots (Rezept beim Start), sonst das des aktiven Rezepts, sonst die Regeln `shot.ziel_von_s`/`shot.ziel_bis_s`. `letzter`: das Ziel, an dem der letzte Shot gemessen ist. `null` heißt kein Ziel, dann keine Wertung. `rezept_id` steht nur, wenn das Ziel aus einem Rezept kommt. `zu_lang_ab_s` ist freiwillig (`null`, auch wenn die Regel vor dem Ende des Rezept-Ziels liegt). Anzeige überall gleich: „zu kurz“ und „zu lang“ gelb, „im Ziel“ grün, ab `zu_lang_ab_s` „zu lang“ rot; solange ein Shot vor `von_s` läuft, bleibt die Zahl neutral.
- `sprache`: die eine Sprache der Maschine, `de`, `en`, `it`, `fr` oder `sv`. Sie gilt für beide Displays und die App. `null`, solange die Hauptplatine sie nicht gemeldet hat; die App nimmt dann ihre zuletzt gezeigte. Umgestellt wird die Einstellung `sprache` der Hauptplatine (0 it, 1 en, 2 de, 3 fr, 4 sv), am großen Display ändert sich derselbe Wert.
- `sprache_display`: wie weit das große Display ist. `fertig`, `wartet` (der ESP schreibt die Seiten mit festem Text im nächsten Standby), `laeuft` (er schreibt gerade), `satz_anders` (auf dem Display liegt ein anderer Seitensatz, diese Seiten bleiben deutsch, bis er mit `display_update.py` aufgespielt ist). Fehlt ohne die Hauptplatine mit eigener Software.
- `matter`: Kurzblock für Statuszeilen, im Web und auf der Display-Leitung gleich. `controller` = Anzahl gekoppelter Controller (Fabrics). Der Block fehlt, wenn das Protokoll keinen Abschnitt `matter` hat; eine Oberfläche zeigt dann „–“. Alles Weitere steht in `GET /api/v1/matter` (§3, Matter).

## 3. REST

Alle Antworten sind JSON, UTF-8. Fehler: HTTP 4xx/5xx mit `{"fehler": "<Text für Menschen>", "code": "<kurz>"}`.

| Methode, Pfad | Inhalt |
|---|---|
| `GET /api/v1/zustand` | §2 |
| `GET /api/v1/vertrag` | `protokoll/erzeugt/protokoll.json` (oder `_demo`), das geltende Protokoll |
| `POST /api/v1/absicht` | §7. Körper `{"art": "eco", "wert": true}`. Antwort 202 `{"id": 18, "zustand": "ausstehend"}` oder 409 `{"fehler": "ab Stufe 2 (Einspeisen)", "code": "nicht_verfuegbar"}` |
| `GET /api/v1/absicht/<id>` | eine Absicht wie in `laufend` |
| `GET /api/v1/verlauf?bereich=30min\|1h\|48h&werte=a,b,c` | Zeitreihen, siehe unten |
| `GET /api/v1/bezuege?anzahl=50` | Liste der Bezüge, neueste zuerst |
| `GET /api/v1/aufheizungen?anzahl=20` | Aufheizvorgänge mit Kurve |
| `GET /api/v1/tage?anzahl=30` | Tageswerte |
| `GET /api/v1/energie` | Energie und „Lohnt Standby?“ |
| `GET /api/v1/wartung` | Wartungs-Erinnerungen mit Stand, Intervall, fällig ab (§11.1) |
| `GET /api/v1/plaene`, `PUT /api/v1/plaene` | Zeitpläne |
| `GET /api/v1/rezepte`, `POST /api/v1/rezepte` | Rezepte, siehe unten |
| `PUT /api/v1/rezepte/<id>`, `POST /api/v1/rezepte/<id>/loeschen`, `PUT /api/v1/rezepte/aktiv`, `PUT /api/v1/rezepte/standard` | Rezept ändern, löschen, anwenden, Standardrezept (`{"id": 3}` oder `{"id": null}`) |
| `GET /api/v1/logbuch?rezept=<id>&anzahl=20` | Logbuch, neueste zuerst |
| `PUT /api/v1/logbuch/<nr>`, `POST /api/v1/logbuch/<nr>/bestes` | Eintrag ergänzen; als bestes ins Rezept übernehmen |
| `GET /api/v1/regeln`, `PUT /api/v1/regeln` | Regelwerte. PUT nimmt `{"<regel-id>": wert, …}`, prüft `bereich`/`werte`/`nur_lesen` und antwortet mit allen Regeln. Shot-Ziel: `shot.ziel_von_s` < `shot.ziel_bis_s` < `shot.warn_ab_s` (nicht gesetzte zählen nicht), geprüft am Stand nach dem ganzen PUT; sonst 400 mit dem Grund am geänderten Feld in `felder` |
| `GET /api/v1/system` | Versionen, Netz, Leitung, Speicher, Box, Display; an der Trägerplatine `leitung.platine`, siehe unten |
| `GET /api/v1/uhr` | `{"quelle": "internet"\|"manuell", "zone": "Europe/Berlin", "gueltig": true, "zeit": "2026-12-24T12:00"}`. `zeit` ist die Ortszeit des ESP, ohne Uhrzeit `null`. Quelle und Zone sind die Regeln `uhr.quelle` und `uhr.zone` (IANA-Name; unbekannte Zone: 400, die bisherige bleibt) |
| `POST /api/v1/uhr` | Zeit stellen: `{"zeit": "JJJJ-MM-TTThh:mm"}` (Ortszeit, 2026 bis 2037) bei `manuell` oder ohne gültige Zeit; `{"ms": <Epoche>}` (Zeit des Handys) nur bei `internet` ohne gültige Zeit, SNTP geht vor. Sonst 409 `quelle`. Antwort wie `GET`. Mit Kennwort nur angemeldet |
| `GET /api/v1/rohdaten` | alle VPs mit Rohwert, gedeutetem Wert, Status, Änderungen; auch VPs, die nicht im Protokoll stehen |
| `GET /api/v1/journal?anzahl=200` | Ereignisprotokoll |
| `POST /api/v1/marke` | `{"text": "ECO an"}` setzt eine Marke ins Journal und in die Rohdaten-Aufzeichnung |
| `GET /api/v1/admin/sicherung`, `POST /api/v1/admin/sicherung` | Einstellungen (Regeln, Pläne) als JSON aus- und einlesen |
| `POST /api/v1/admin/neustart` | Neustart von N (Simulator: setzt Modell zurück) |
| `POST /api/v1/admin/ota` | Firmware-Upload. Im Simulator 501 „nicht im Simulator“ |
| `GET /api/v1/matter` | Matter: Gerät, Kopplungscodes, Controller, Endpunkte mit aktiv/wartet. 404, wenn das Protokoll kein `matter` hat. Siehe unten |
| `POST /api/v1/matter` | `{"aktion": "zuruecksetzen"}` entfernt alle Controller. Nur Simulator: `koppeln_simulieren`, `befehl_simulieren`. Siehe unten |
| `GET`, `POST /api/v1/muehle` | Mühle an der smarten Steckdose |
| `GET`, `POST /api/v1/waage` | Funkwaage suchen, einrichten, tarieren |
| `GET`, `POST /api/v1/waage/dosis` | zweite Waage und die Siebträger mit Leergewicht |
| `GET`, `POST /api/v1/regel/waage` | Livewerte der Waage und der laufende Bezug, siehe „Waage“ |
| `GET`, `POST /api/v1/mqtt` | MQTT für Home Assistant und andere |
| `GET`, `POST /api/v1/zugang` | freiwilliges Kennwort. Ist eines gesetzt, antworten Einrichten, Automatiken und Updates ohne Anmeldung mit 401 `kennwort`. Lesen und Bedienen bleiben frei |
| `POST /api/v1/platine/anzeige/roh` | großes Display neu bespielen, nur für `werkzeuge/display_update`, braucht Hauptplatine 1.8 und Standby |
| `POST /api/v1/sim` | nur Simulator, §9 |
| `GET /api/v1/ereignisse` | SSE, §4 |

### Software der Originalplatine (nur Trägerplatine Z1)

Auf der Originalplatine läuft die Originalsoftware oder unsere eigene. N erkennt sie durch Zuhören oder nimmt die Einstellung `platine.software` (`auto` ab Werk, `original`, `eigen`; `PUT /api/v1/regeln`, wirkt sofort). Regel der Erkennung: `protokoll/regel_protokoll.md`. `GET /api/v1/system` enthält nur dort:

```json
"leitung": {"platine": {"wahl": "auto", "erkannt": "original", "quelle": "original", "rahmen_original": 1240, "rahmen_eigen": 0,
                        "wechsel": 1, "zurueckgehalten": 0}}
```

`erkannt` = Software, die N gerade kennt, `null` = noch keine. `quelle` = woher Zustand, Matter und Display ihre Werte nehmen. `wechsel` = Erkennungen und Wechsel seit dem Start. `zurueckgehalten` = Sendungen, die N verworfen hat, weil die Software nicht erkannt oder nicht mehr zu hören war. Was nur an der Sendefreigabe scheitert, zählt wie bisher `leitung.bruecke.unterdrueckt`.

Ist die Quelle `eigen`, enthält `GET /api/v1/zustand` den Block `regel` und die Pfade unter `/api/v1/regel` antworten wie auf der Ersatzplatine (`firmware/n/LIESMICH.md`), mit diesen Unterschieden:

- `regel.geraet`: `ersatzplatine` oder `originalplatine` (Gerätekennung aus HALLO_ANTWORT). `regel.senden`: `false` ohne Sendefreigabe.
- Ohne Sendefreigabe antworten `POST /regel/befehl` und `PUT /regel/einstellungen/<name>` sofort mit 409, Code `sendefreigabe`.
- `/regel/stm32` und `/regel/stm32/update` antworten auf der Originalplatine mit 404, Code `kein_stm32`; `/mini/*` gibt es dort nicht.

Ist die Quelle `original`, fehlt der Block, und `/api/v1/regel` antwortet mit 404. Der Block kann im laufenden Betrieb kommen und gehen. Beim Wechsel sind alle Werte `null`, bis die neue Quelle liefert, und laufende Absichten enden als `gescheitert`.

### Verlauf

```json
{"bereich": "1h", "start_ms": 1765140065000, "schritt_ms": 1000,
 "reihen": {"kessel.kaffee.ist": [93.0, 93.0, null, 92.5], "kessel.kaffee.heizt": [1, 1, null, 0]},
 "status": {"kessel.kaffee.ist": "wahrscheinlich", "kessel.kaffee.heizt": "offen"}}
```

`30min` und `1h` mit 1 s Schritt, `48h` mit 60 s Schritt (Mittelwert, bei bool der Anteil 0…1). `null` = Lücke. Reihen für Werte ohne Quelle sind komplett `null`. Der kleine Bau (ESP32-C3) hält nur 300 s in Sekunden: dort kommen `30min` und `1h` als Minutenwerte (`schritt_ms` 60000, 30 bzw. 60 Punkte, der letzte ist die laufende Minute), `48h` als die gespeicherten 3 h.

### Bezüge

```json
{"status": "wahrscheinlich",
 "bezuege": [{"nr": 412, "start_ms": 1765123456000, "dauer_s": 27.4, "klasse": "bezug",
              "kaffee_start": 93.2, "kaffee_min": 89.0, "dampf_start": 124.0,
              "bewertung": "ziel", "erholung_s": 41, "unter_soll": true, "kurve_kaffee": [93.2, 92.8, …]}]}
```

`unter_soll`: mindestens ein Messpunkt des Kaffeekessels lag während des Bezugs unter dem Soll. Ist er `false`, meldete die Maschine den ganzen Bezug über das Soll statt einer Messung. Dann sagen `kaffee_start`, `kaffee_min` und `kurve_kaffee` nichts über die Temperatur, `erholung_s` ist `null`, und die Weboberfläche zeigt „Temperatur beim Bezug nicht sichtbar (Maschine meldet Soll)“.

Je Kessel gibt es dazu die abgeleiteten Werte `kessel.kaffee.am_soll` / `kessel.dampf.am_soll` (true: Ist = Soll, keine Messung; false: Ist < Soll; null: unbekannt, auch im Takt nach einem Sollwechsel) und `kessel.*.am_soll_seit` (Zeitpunkt, ab dem `am_soll` true ist). Ist > Soll wurde nie beobachtet; tritt es auf, ist `am_soll` false und im Journal steht einmal „Kaffee: Ist über Soll (…)“.

`klasse` ∈ `geste | spuelen | bezug | reinigung | wasser`. `bewertung` ∈ `kurz | ziel | lang | warnung` nach den Regeln `shot.*`, nur bei `klasse = bezug`. `null` auch, wenn der Bezug gewogen ist und von Hand unter 80 % des Zielgewichts endete, etwa ein Ristretto; `lang` und `warnung` bleiben. `kurve_kaffee` mit 1 s Schritt. `status` = Status von `bezug.laeuft`. Ist er `offen`, ist die Liste leer.

### Aufheizungen

```json
{"aufheizungen": [{"start_ms": 1765111111000, "art": "kalt", "start_temp": 21.0,
                   "bis_z_s": 1080, "bis_bereit_s": 1980, "abgebrochen": false,
                   "schritt_ms": 5000, "kaffee": [21.0, 23.4, …], "dampf": [21.0, 22.1, …]}],
 "mittel_kalt_s": 1950, "mittel_warm_s": 620}
```

`art = kalt`, wenn beide Kessel beim Ein unter 60 °C lagen, sonst `warm`.

### Tage

```json
{"tage": [{"datum": "2026-12-07", "bezuege": 4, "spuelen": 2, "reinigung": 0, "kaffee_g": 72,
           "laufzeit_min": 185, "bereit_min": 140, "aufheizungen": 1, "aufwaermzeit_min": 32.5,
           "energie_kwh": 1.42}]}
```

Felder ohne Quelle sind `null`.

### Energie

```json
{"status": "geplant", "leistung_w": null, "heute_kwh": null, "woche_kwh": null, "monat_kwh": null,
 "preis_ct_kwh": 35, "kosten_monat_eur": null, "warmhalten_w": null,
 "takt": {"pulse_h": null, "anteil": null},
 "lohnt_standby": [{"pause_min": 30, "ersparnis_wh": null, "wartezeit_min": null}, …]}
```

`lohnt_standby` für Pausen 15, 30, 45, 60, 90, 120, 180, 240 min: Ersparnis = Warmhalten × Pause − Energie fürs erneute Aufheizen; Wartezeit = erwartete Aufwärmzeit aus dem Warmstart-Mittel nach dieser Pause. Ohne Shelly schätzt N `geschaetzt` aus der Heizdauer (wenn `heizt` belegt ist) und der Nennleistung, sonst `null`.

### Pläne

```json
{"aktiv": true, "abwesend_bis": null,
 "plaene": [{"id": "p1", "name": "Werktag", "tage": [1, 2, 3, 4, 5], "art": "bereit_um", "zeit": "06:45", "aus": "09:00", "aktiv": true},
            {"id": "p2", "name": "Wochenende", "tage": [6, 7], "art": "ein_um", "zeit": "08:30", "aus": "12:00", "aktiv": true}],
 "naechste": {"art": "ein", "ms": 1765172400000, "plan": "p1", "text": "Mo 06:13 ein (bereit 06:45)"}}
```

Tage nach ISO, 1 = Montag. `art = bereit_um` heißt: N schaltet so früh ein, dass die Maschine zur Zeit bereit ist (erwartete Aufwärmzeit + 5 min Reserve). `aus` ist optional (Standby). Liegt `aus` nicht nach `zeit`, gilt es am Folgetag („18:00 bis 01:00“). Läuft dann schon das Zeitfenster eines Plans, entfällt dieses Aus. Ab Werk gibt es **keine Pläne**. Eine Stufen-Sperre gibt es nicht: Ein Plan schaltet, sobald die Absicht für die Quelle `zeitplan` verfügbar ist (Weg vollständig, `fern_ein.modus` erlaubt Ein). Ist sie es nicht, zeigt `naechste.text` „würde … (noch nicht aktiv: Grund)“.
Feld `modus` je Plan (`bereit`, `abgesenkt`, `aus`) und Block `leerlauf` in der Antwort: §11.2. `system` hat zusätzlich den Block `bootschutz`: §11.3.

### Rezepte und Logbuch

Ein Rezept hält, was du einträgst. Was du nicht einträgst, ist `null`; Beispielrezepte gibt es nicht.

```json
{"rezepte": [{"id": 1, "kurzname": "Huila", "bohne": null, "roester": null, "roestdatum": null, "getraenk": "Espresso",
              "dosis_g": 18.0, "ausbeute_g": null, "ziel_von_s": 27, "ziel_bis_s": 30, "kaffee_soll": 94, "dampf_soll": null,
              "mahlgrad": null, "notiz": null, "bestes_nr": null,
              "vorbruehen_an": true, "vorbruehen_ms": 3000, "vorbruehen_pause_ms": 5000}],
 "aktiv": 1, "standard": null, "anwenden": null, "rezepte_max": 20, "eintraege_max": 500, "eintraege_belegt": 12,
 "speicher": {"rezepte_bytes": 84, "rezepte_bytes_max": 16368, "logbuch_bytes": 636, "logbuch_bytes_max": 49136}}
```

- Pflicht ist nur `kurzname` (höchstens 16 Zeichen). Texte: `bohne`/`roester` 40, `getraenk` 24, `mahlgrad` 16, `notiz` 120 Zeichen. `roestdatum` als `JJJJ-MM-TT`.
- `dosis_g`/`ausbeute_g` > 0 bis 6553,5 in Schritten von 0,1. `ziel_von_s`/`ziel_bis_s` nur gemeinsam, ganze Sekunden 10–60, von < bis.
- `kaffee_soll` 40–100 °C, `dampf_soll` 40–126 °C, sonst 400.
- Fehler: 400 `{"fehler": "Rezept ungültig", "code": "ungueltig", "felder": {"kaffee_soll": "40 bis 100 °C"}}`, 404 `nicht_gefunden`, 409 `voll` (mehr als 20 Rezepte oder Speicher voll), 503 ohne Speicher.
- `id` wird nie wiederverwendet. Wird das aktive Rezept gelöscht, ist `aktiv` `null`. Logbuch-Einträge behalten ihre `rezept_id`.
- Ende des Bezugs: `ende_art` `null` (wie die Regel), `aus`, `gewicht`, `verhaeltnis` (Brew Ratio, ab 0.4.14), `zeit` oder `zuerst`, `ende_s` (3–180, `null` = wie die Regel). Zielgewicht ist `ausbeute_g`, das Verhältnis `ausbeute_g` ÷ `dosis_g`.
- `siebtraeger` (ab 0.4.16): Nummer aus `waage/dosis` (1–255) oder `null` = am Gewicht erkennen.
- Vorbrühen: `vorbruehen_an` `null` (beim Anwenden unverändert), `false` oder `true`; bei `true` sind `vorbruehen_ms` (500–8000) und `vorbruehen_pause_ms` (500–10000) Pflicht, ganze Millisekunden.

**Anwenden** (`PUT rezepte/aktiv`, im Kern `nrz_anwenden`): stellt, was im Rezept steht, über die Absichten `soll_kaffee`/`soll_dampf`, die Einstellungen `vorbruehen_*` und die Regeln `shot.ziel_von_s`/`shot.ziel_bis_s` (`shot.warn_ab_s` rückt mit, wenn es sonst im Fenster läge). Die Antwort nennt den Stand, `GET rezepte` zeigt ihn, solange etwas offen ist oder fehlschlug:

```json
{"aktiv": 3, "anwenden": {"id": 3, "stand": "wartet|laeuft|ok|fehler",
  "teile": [{"teil": "kaffee_soll|dampf_soll|vorbruehen|zielfenster", "stand": "offen|ok|fehler", "grund": null}]}}
```

Während eines Bezugs wartet das Anwenden. Ein von Hand geändertes Shot-Ziel geht bis zum nächsten Anwenden vor das Rezept. Der letzte Shot behält das Fenster, nach dem er bewertet wurde. Das Standardrezept wird angewendet, wenn die Maschine aus dem Standby kommt (auch nach dem Netz-Ein) und ein anderes aktiv ist.

**Großes Display, Tab „Shots“** (`n_shots.c`, Seiten 26 Liste, 31 Rezept, 33 Shot): Der ESP schreibt jeden Buchstaben als Bild (Basisgrafik, `firmware/dwin/glyphen.py`) in 0x3A00, 0x3B40 und 0x3C40, die Ziffern und Linien des Shot-Ziels in 0x39F0–0x39F5 (Linien nur, wenn von 15–27 und bis 28–45 liegt, sonst keine) und in 0x3D00, welchen Streifen von Seite 40 das Display als Leiste auf die Hauptseite kopiert (Befehl 0x0006, zehn Worte; Null = eingebaute Leiste). 0x3D60 (24 Worte, ab 0.3.7) legt auf der Seite Rezept den Zustand deckend auf die drei Tasten: je Zustand eine Quellseite 41–43 (Aktiv, Nach dem Bezug, Standard), je Sprache ein Streifen von 52 Zeilen; Null = eingebaute Tasten. Der Verlauf zeigt die 10 neuesten Shots. Tasten 176/177 (Umschalter), 178 (Menü „Rezepte“: Übersicht), 180 (Leiste), 181 (Menü „Shots“: Verlauf), 182–188 (Zeilen, Blättern), 190–194 und 196 (Sterne, Speichern), 197 (Taste an/aus), 198/199 (Verwenden, Standard), 219–226 (Seite 58: Ende und Ziele), 228–241 (Seite 99: Rezept bearbeiten, je Wert − / +; Werte in 0x3F20). Regel: `anzeige.shots_taste` (Werk an). Seite 57 „Uhrzeit“: Ziffern in 0x3D20, Quelle und Steller in 0x3D46/0x3D47, Tasten 204/205 (Internet, manuell) und 206–215 (− / + für Stunde, Minute, Tag, Monat, Jahr). `POST logbuch/<nr>/rezept` legt aus einem Bezug ein Rezept an.

**Tauschdatei** (nur die Weboberfläche, `rezept_datei.js`; höchstens 128 KB und 100 Rezepte, unbekannte Felder werden übergangen):

```json
{"format": "espresso-rezepte", "version": 1,
 "rezepte": [{"kurzname": "Huila", "dosis_g": 18, "ausbeute_g": 36, "ziel_von_s": 27, "ziel_bis_s": 30, "kaffee_soll": 94,
              "vorbruehen_an": true, "vorbruehen_ms": 3000, "vorbruehen_pause_ms": 5000}]}
```

**Logbuch:** Am Ende jedes Bezugs (Klasse `bezug`) legt N einen Eintrag an:

```json
{"eintraege": [{"nr": 23, "rezept_id": 1, "start_ms": 1765143600000, "dauer_s": 28.0, "kaffee_soll": 94,
                "dosis_g": null, "ausbeute_g": null, "mahlgrad": null, "notiz": null, "bewertung": null}]}
```

- `nr` ist die Bezugsnummer. `rezept_id` ist das Rezept, das beim Start aktiv war, sonst `null`.
- `kaffee_soll` ist das Soll, das die Maschine beim Start gemeldet hat (kein Messwert), sonst `null`. `start_ms` ist `null` ohne gestellte Uhr.
- Wird der Bezug später zur Reinigung umgedeutet, fällt ein unberührter Eintrag weg.
- `PUT logbuch/<nr>` nimmt `dosis_g`, `ausbeute_g`, `mahlgrad`, `notiz`, `bewertung` (1–5) und `rezept_id`.
- Stand eine Waage unter der Tasse oder endete der Bezug von selbst, kommt `waage` dazu, siehe „Waage“. Ältere Einträge haben das Feld nicht.
- `POST …/bestes` übernimmt Dosis, Ausbeute, Mahlgrad und Kaffee-Soll, soweit gesetzt, ins Rezept und setzt `bestes_nr`. Das Shot-Ziel bleibt.

**Bewertung mit Rezept:** Hat das Rezept des Bezugs ein Shot-Ziel, gilt es für `bezug.letzter.urteil` und die Bewertung statt `shot.ziel_*` (§2, `shot_ziel`). `shot.warn_ab_s` gilt nur, wenn es hinter `ziel_bis_s` liegt. Ändert sich ein Ziel, bewertet N die gespeicherten Bezüge neu. `bezug.kaffee_g_heute` zählt je Bezug die Dosis des Eintrags, sonst die des Rezepts, sonst `shot.dosis_g`. Fehlt eine davon, ist es `null`.

### Waage

`GET /api/v1/regel/waage`, derselbe Block steht im Zustand unter `regel.waage`:

```json
{"quelle": "funk", "stand": "an", "da": true, "gewicht_g": 231.4, "bezug": true, "netto_g": 19.0, "ziel_g": 38.0, "ziel_quelle": "rezept",
 "dosis_g": 18.0, "dosis_gemessen": false, "verhaeltnis": 1.06, "ziel_verhaeltnis": 2.11, "fluss_gs": 1.9, "stopp_in_s": 9.1,
 "ende": {"art": "gewicht", "quelle": "rezept", "zeit_s": 35, "ab": "hebel", "tropfen_braucht_notgrenze": false, "notgrenze_s": null},
 "beenden": true, "von_hand": false, "gewicht_zaehlt_nicht": null, "vorlauf_g": 1.8, "gelernt_aus": 6,
 "stopp_gesendet": false, "stopp_abgelehnt": false, "ziel_erreicht": false, "energie_wh": null, "letzter": null}
```

- `quelle`: `funk`, `platine` (Waage der Ersatzplatine) oder `null`. `stand`: `getrennt`, `aus`, `an`, `still` (verbunden, aber keine Werte) oder `null`. `aus` ist zwischen den Bezügen normal: Der Hebel schaltet sie ein, die ersten 1 bis 3 s des Bezugs ist `netto_g` deshalb `null`. Kommt in 6 s kein Wert, steht `gewicht_zaehlt_nicht` auf `waage_weg`.
- `netto_g` ist, was seit dem Hebel dazukam, auch noch beim Nachtropfen. `ziel_quelle`: `rezept`, `regel`, `bezug` (über `POST` gesetzt), `dosis` (gewogene Dosis × Verhältnis, nur bei `ende.art` `verhaeltnis`).
- `dosis_gemessen`: `dosis_g` ist die gewogene Menge, sonst die aus Rezept oder Regel. Sie gilt für den nächsten Bezug, der länger als `bezugsklassen.spuelen_bis_s` läuft, Spülen und Rückspülen verbrauchen sie nicht. Standby verwirft sie. Liegt sie mehr als 30 % neben der eingestellten, zählt sie nicht. Reihenfolge beim Ziel: von Hand, bei `verhaeltnis` die gewogene Dosis, Rezept, Regel. Bei allen anderen Arten ändert sie nur `ziel_verhaeltnis`.
- `gewicht_zaehlt_nicht`: `waage_weg`, `waage_neu`, `waage_aus`, `tariert`, `tasse_weg`, `stoss`, `lief_schon`, `abgelehnt`. Dieser Bezug endet dann nur noch nach Zeit oder von Hand. Tariert eine Direktfunk-Waage im Bezug und erkennt die Maschine den Sprung auf null, rechnet sie weiter und meldet nicht `tariert`, außer nach einer Lücke, bei Unruhe oder ohne Tasse.
- `vorlauf_g`: so viel tropft nach dem Stopp erfahrungsgemäß nach. `gelernt_aus`: Zahl der Bezüge, aus denen das stammt.
- `POST`: `{"aktion": "von_hand", "an": true}` (nächster oder laufender Bezug endet nicht von selbst), `{"aktion": "ziel", "ziel_g": 38}` (5–500, `null` = zurück zu Rezept oder Regel), `{"aktion": "dosis", "g": 18.3}` (`null` = wieder die eingestellte, im Bezug 400), `{"aktion": "lernen_loeschen"}`.

Im Logbuch-Eintrag:

```json
{"waage": {"gewicht_g": 38.2, "ziel_g": 38.0, "dosis_g": 18.0, "dosis_gewogen": true, "verhaeltnis": 2.12, "ende_art": "gewicht", "beendet": "gewicht", "hinweis": null,
           "gewicht_zaehlt_nicht": null, "stopp_g": 36.3, "fluss_gs": 1.9, "bezug_s": 28.4, "tropfen_s": 7.1, "gelernt": true, "ungenau": false,
           "waage_neu": false, "waage_rest_s": 165, "kurve": true}}
```

- `dosis_gewogen`: `false` heißt, `dosis_g` ist die Menge aus Rezept oder Regel oder von Hand eingetragen. Bezüge, die eine ältere Software gespeichert hat, melden immer `true`.
- `beendet`: `gewicht`, `zeit`, `notgrenze` oder `null` (von Hand). `hinweis`: `feiner` oder `groeber` für den Mahlgrad, sonst `null`.
- `GET /api/v1/logbuch/<nr>/kurve` → `{"nr": 23, "abstand_s": 0.5, "gewicht_g": [0, 0, 0.4, …]}`, höchstens 120 Punkte. 404, wenn es keine gibt: Für alte Bezüge weicht zuerst die Kurve, dann der Eintrag.

### System

```json
{"simulator": true, "stufe": "1a",
 "n": {"fw": "sim-0.1", "laufzeit_s": 5230, "heap_frei": null, "heap_min": null, "start_stapel_frei": null, "wlan": {"ssid": "…", "rssi": -58, "ip": "127.0.0.1"},
       "ntp": {"ok": true, "letzte_ms": 1765143600000}},
 "b": {"fw": null, "verbunden": true},
 "display": {"verbunden": false, "fw": null, "link": null, "seit_ms": null},
 "leitung": {"m_d": {"baud": 115200, "rahmen": 61850, "crc_fehler": 0, "abbrueche": 0},
             "d_m": {"baud": 115200, "rahmen": 61630, "crc_fehler": 0, "abbrueche": 0}},
 "speicher": {"verlauf_1s_h": 1, "verlauf_1min_h": 48, "tage": 40, "bezuege": 200, "aufheizungen": 30,
              "dauerhaft": {"aktiv": true, "geladen": true, "bytes": 749568, "verlauf_gesichert_bis_ms": 1765143540000,
                            "bereiche": {"bezuege": {"sektoren": 18, "geladen": 1, "verworfen": 0, "saetze": 1, "bytes": 96,
                                                     "loeschungen": 1, "fehler": 0, "letzte_ms": 1765143500000}, "…": {}}}},
 "vertrag": {"stand": "2026-12-07", "art": "echt", "werte": {"belegt": 3, "wahrscheinlich": 16, "hypothese": 1, "offen": 9, "geplant": 16}}}
```

### Rohdaten

```json
{"vps": [{"adr": "1011", "name": "temp_a", "status": "wahrscheinlich", "roh": [1021], "wert": 21,
          "geaendert_ms": 1765143665000, "aenderungen": 412, "im_vertrag": true}],
 "seite": 2, "letzte_taste": {"code": 9, "seite": 4, "ms": 1765140000000}}
```

### Matter

N ist ein Matter-Gerät (ab Stufe 1a). Die Endpunkte stehen im Protokoll unter `matter.endpunkte` und verweisen auf Werte und Absichten. Der Generator prüft die Bezüge. Antwort von `GET /api/v1/matter` (gekürzt):

```json
{"stand": "2026-12-08", "simulator": true, "gekoppelt": true, "kopplungsbereit": false,
 "controller_anzahl": 1, "max_controller": 5,
 "geraet": {"name": "Rocket R58", "hersteller": "Eigenbau", "vendor_id": 65521, "vendor_id_hex": "0xFFF1",
            "product_id": 32768, "product_id_hex": "0x8000", "test_ids": true, "entdeckung": ["ble"], "entdeckung_bits": 2},
 "kopplung": {"manuell": "24698625604", "manuell_lesbar": "2469-862-5604", "qr": "MT:Y.K9042C00LJPI3QX00",
              "diskriminator": 2648, "passcode": 41957258, "entdeckung": ["ble"], "demo": true},
 "controller": [{"fabric_index": 1, "label": "Apple Home", "vendor_id": null, "seit_ms": 1765143600000}],
 "endpunkte": [
  {"id": 1, "name": "Kaffeekessel", "typ": "temperatursensor", "stufe": "1a", "geplant": false,
   "geraetetyp": "0x0302", "geraetetyp_name": "Temperature Sensor", "cluster": "0x0402", "attribut": "MeasuredValue",
   "wert_id": "kessel.kaffee.ist", "wert_status": "wahrscheinlich", "wert": 94.0, "einheit": "°C", "matter_wert": 9400,
   "zustand": "aktiv", "grund": null},
  {"id": 4, "name": "Maschine", "typ": "ein_aus", "stufe": "1b", "geplant": false, "geraetetyp": "0x010A",
   "wert_id": "maschine.standby", "gleich": false, "matter_wert": false, "zustand": "aktiv", "grund": null,
   "befehle": {"ein": {"absicht": "ein", "wert": null, "verfuegbar": false, "grund": "läuft schon"},
               "aus": {"absicht": "standby", "wert": null, "verfuegbar": true, "grund": null}}},
  {"id": 5, "name": "ECO", "typ": "ein_aus", "stufe": "2", "geplant": true, "zustand": "wartet",
   "grund": "geplant: braucht matter in den Quellen der Absicht eco"}]}
```

- Typen: `temperatursensor` (Gerätetyp 0x0302, Cluster Temperature Measurement 0x0402, `matter_wert` in 0,01 °C), `ein_aus` (On/Off Plug-in Unit 0x010A, Cluster On/Off 0x0006), `kontaktsensor` (Contact Sensor 0x0015, Cluster Boolean State 0x0045, `true` = geschlossen). `matter_wert` = `wert == gleich` bei bool und enum.
- **Endpunkt aktiv oder wartet** (Regel im Kopf von `protokoll.yaml`; N prüft in dieser Reihenfolge, der erste Treffer ist `grund`):
  1. `geplant: true` → „geplant: <text>“.
  2. Systemstufe < `stufe` → „ab Stufe X (Label)“.
  3. Status des Werts zur Laufzeit nicht `belegt` oder `wahrscheinlich` → „<Label>: noch unbekannt“ bzw. „noch nicht belegt“.
  4. Nur `ein_aus`: beide Absichten müssen für die Quelle `matter` grundsätzlich gehen (§7 Schritte 1–3). Sonst „<Absicht>: <Grund>“.

  Wartende Endpunkte melden nichts an Matter. Ein Wert `null` (noch nicht gemessen) lässt den Endpunkt aktiv. Die Lage im Moment (Sperre, Zustand, Fern-Ein, §7 Schritte 4–6) macht den Endpunkt nicht wartend. Sie lehnt nur den einzelnen Befehl ab und steht in `befehle`.
- **Befehle sind Absichten** mit Quelle `matter`: Ein → `ein.absicht`, Aus → `aus.absicht` (Maschine: Ein = `ein`, Aus = `standby`, der Netzschalter bleibt an). Für `ein` gilt §7 Schritt 6 wie für jede Fernquelle: im Modus `frei` geht Ein über Matter durch, Sperre und Fehler halten es auf. Ablehnung: der Controller bekommt einen Fehler; im Simulator 409 mit `grund`.
- Matter-Status meldet nie optimistisch: `OnOff` folgt dem beobachteten Wert (`maschine.standby`), nicht dem Befehl.
- **Endpunkt 12 „Mühle“** steht nicht im Protokoll: Die Steckdose der Mühle als `ein_aus`, außer bei `typ` `matter`: Die hängt schon selbst in Apple Home und wäre dort doppelt. Er kommt und geht im Betrieb mit der eingerichteten Steckdose (`N_MATTER_MUEHLE`, hinter dem Sammelpunkt 11), alle anderen Nummern bleiben. Schalten geht denselben Weg wie `POST /api/v1/muehle` `schalten`. Im sicheren Modus wird der Befehl abgelehnt. Gemeldet wird, was die Steckdose bestätigt hat. Antwortet sie nicht, ist `zustand` „wartet“ mit `grund` „antwortet nicht“ und in Matter `Reachable` falsch. `wert_id` ist `muehle` und kein Wert aus dem Protokoll, `stufe` ist `null`, `befehle` fehlt.
- Endpunkt 7 („Wartung fällig“) und 10 („Gefahr Heizung“) gibt es nicht mehr, die Nummern werden nicht neu vergeben. Der Boot-Schutz (§7 Schritt 3a, §11.3) macht Ein/Aus-Endpunkte nicht wartend, er lehnt nur die einzelnen Befehle ab (`befehle.*.grund`).

`POST /api/v1/matter`:

| `aktion` | Felder | Wirkung |
|---|---|---|
| `zuruecksetzen` | – | alle Controller entfernen (Fabrics löschen), danach wieder kopplungsbereit. WLAN und Einstellungen bleiben. Antwort `{"ok": true, "text": "…", "entfernt": 2}` |
| `koppeln_simulieren` | `name` (optional) | nur Simulator: ein Controller koppelt (höchstens 5, sonst 409) |
| `befehl_simulieren` | `endpunkt`, `an` (bool) | nur Simulator: Befehl eines Controllers an einen Endpunkt, wie über Matter. 409, wenn nicht gekoppelt, der Endpunkt wartet oder die Absicht nicht verfügbar ist; sonst Antwort der Absicht (202) |

Unbekannte `aktion` → 400. Im Simulator liegen die Kopplungsdaten fest (Demo, `"demo": true`), die Controller nur im Speicher (nach Neustart nicht gekoppelt).

## 4. Ereignisse (`GET /api/v1/ereignisse`, Server-Sent Events)

| `event:` | `data:` | wann |
|---|---|---|
| `zustand` | Zustand wie §2 | 2× pro Sekunde und sofort bei Änderung von `maschine.zustand`, `laufend`, `meldungen` oder `shot_ziel` |
| `absicht` | ein Eintrag wie in `laufend` | bei jedem Wechsel ausstehend → erledigt/gescheitert |
| `bezug` | `{"phase": "start"\|"ende", "bezug": {…wie in /bezuege}}` | Flanken von `bezug.laeuft` |
| `meldung` | ein Eintrag wie in `meldungen` | neue Meldung |
| `journal` | ein Journaleintrag | neuer Eintrag |

Die Web-Oberfläche verbindet sich per `EventSource` und fällt auf Abfrage von `/zustand` jede Sekunde zurück, wenn SSE nicht geht. Ein `: ping`-Kommentar alle 10 s hält die Verbindung.

## 5. Display-Leitung N ↔ D

### Rahmen

```
COBS( nutzdaten || crc32_le(nutzdaten) ) || 0x00
```

- `nutzdaten`: UTF-8-JSON-Objekt mit Feld `typ`, ohne Leerzeichen. Höchstens 16384 Byte.
- `crc32`: IEEE 802.3, wie `zlib.crc32`, 4 Byte little-endian.
- COBS mit 0x00 als Trenner. Ein Empfänger, der mitten im Strom beginnt, verwirft alles bis zur ersten 0x00.
- Rahmen mit falscher CRC oder kaputtem JSON werden still verworfen und gezählt.
- Referenz: `werkzeuge/displaylink.py` (mit `--test`).

Prüfvektoren (beide Seiten müssen genau diese Bytes erzeugen und lesen):

```
{"typ":"lebt"}
13 7B 22 74 79 70 22 3A 22 6C 65 62 74 22 7D 28 12 B9 76 00

{"typ":"hallo","link":1,"vertrag":"2026-12-07","fw":"0.1.0","rolle":"display"}
53 7B 22 74 79 70 22 3A 22 68 61 6C 6C 6F 22 2C 22 6C 69 6E 6B 22 3A 31 2C 22 76 65 72 74 72 61 67 22 3A 22 32 30 32 36 2D 31 32 2D 30 37 22 2C 22 66 77 22 3A 22 30 2E 31 2E 30 22 2C 22 72 6F 6C 6C 65 22 3A 22 64 69 73 70 6C 61 79 22 7D 93 60 4C AB 00

{"typ":"absicht","id":7,"art":"soll_kaffee","wert":94}
3B 7B 22 74 79 70 22 3A 22 61 62 73 69 63 68 74 22 2C 22 69 64 22 3A 37 2C 22 61 72 74 22 3A 22 73 6F 6C 6C 5F 6B 61 66 66 65 65 22 2C 22 77 65 72 74 22 3A 39 34 7D BF 34 70 6A 00

{"typ":"lebt","n":25}            (CRC 9F B1 0E 00 enthält 0x00)
19 7B 22 74 79 70 22 3A 22 6C 65 62 74 22 2C 22 6E 22 3A 32 35 7D 9F B1 0E 01 00
```

### Nachrichten

| Richtung | `typ` | Felder | Zweck |
|---|---|---|---|
| D→N | `hallo` | `link`, `vertrag`, `fw`, `rolle: "display"` | beim Start und nach jedem Verbindungsverlust |
| N→D | `hallo` | `link`, `vertrag`, `fw`, `rolle: "n"`, `stufe` | Antwort. Passt `link` nicht, zeigt D „Version passt nicht“ und sendet nur noch `hallo` alle 5 s |
| N→D | `zustand` | `daten`: Zustand wie §2 | 4× pro Sekunde. Gilt zugleich als Lebenszeichen |
| N→D | `ereignis` | `art` (wie SSE-`event`), `daten` | sofort |
| D→N | `lebt` | – | jede Sekunde |
| D→N | `anfrage` | `id`, `pfad` (z. B. `"/api/v1/verlauf?bereich=30min&werte=kessel.kaffee.ist"`) | liest wie ein GET; nur `/api/v1/…`-Pfade |
| N→D | `antwort` | `id`, `status` (HTTP-Code), `daten` | Antwort auf `anfrage`, `absicht` oder `regeln` |
| D→N | `absicht` | `id`, `art`, `wert` | wie `POST /api/v1/absicht`, Quelle `lokal` |
| D→N | `regeln` | `id`, `regeln` (Objekt `{"<id>": wert}`) | wie `PUT /api/v1/regeln`, Quelle `lokal`. N nimmt von D nur `anzeige.aussehen` an (Auswahl am Display, Seite Info), sonst 403; Antwort wie `PUT` |
| D→N | `beruehrung` | – | höchstens alle 10 s bei Bedienung. N zählt das als lokale Anwesenheit |

Zeitverhalten:

- D wartet nach `hallo` 1 s auf Antwort, dann erneut (bis 5 s Abstand).
- **Kommt 3 s kein `zustand`, zeigt D „Keine Daten von der Box“** (§8). Nach 10 s ohne Daten zusätzlich: „Original-Display nutzen“.
- N gilt das Display nach 3 s ohne `lebt` als getrennt (`system.display.verbunden = false`).
- `id` zählt D hoch (1…65535, dann wieder 1). Antworten ohne passende offene `id` verwirft D.
- Größter Rahmen in der Praxis: `zustand` mit etwa 6 KB. Bei 921600 Baud sind das 65 ms, bei 4 Hz rund 26 % der Leitung.

## 6. Abgeleitete Werte (Referenzlogik von N)

Der Simulator rechnet sie genau so. N übernimmt die Logik später in C++.

- **`zustandsautomat`** (`maschine.zustand`), in dieser Reihenfolge:
  1. `verbindung.maschine = still` → `aus`
  2. nur Startrahmen → `start`
  3. `fehler.nummer > 0` → `fehler`
  4. `maschine.standby = true` (nur wenn Status ≥ wahrscheinlich) → `standby`
  5. `eco.an = true` (dito) → `eco`
  6. `bezug.laeuft = true` (dito) → `bezug`
  7. `bereitschaft.phase = bereit` → `bereit`
  8. `bereitschaft.phase ∈ {aufheizen, gruppe}` → `aufheizen`
  9. sonst `unbekannt`
- **`seit_ein_flanke`**: Sekunden seit dem letzten Wechsel von `aus`/`start`/`standby`/`eco` in einen der übrigen Zustände.
- **`uhr_aus_1019_101d`**: `20YY-MM-DDTHH:MM:00` aus VP 101D/101C/101B/101A/1019.
- **`uhr_minus_ntp`**: Uhr der Maschine minus Zeit von N, gerundet auf 60 s. Ab |Abweichung| ≥ 2 min Meldung `hinweis` „Uhr der Maschine geht X vor/nach“.
- **`bereitschaftsregel`** (Y/Z/N aus dem Architektur-Entwurf §9.1), je Kessel, der an ist (Dampf zählt nur, wenn `kessel.dampf.an` nicht `false` ist):
  - Z = Soll + `bereitschaft.z_offset_k`.
  - `aufheizen`, solange ein aktiver Kessel unter Z liegt.
  - `gruppe`, sobald alle ≥ Z: Wartezeit `bereitschaft.n_min` läuft (Brühgruppe wärmt nach). Bei Warmstart (Kaffee beim Ein ≥ 60 °C) entfällt die Wartezeit.
  - `bereit` nach Ablauf der Wartezeit. `bereit_seit` = Zeitpunkt.
  - Rückfall auf `aufheizen`, wenn ein Kessel außerhalb eines Bezugs und nicht innerhalb von 120 s nach einem Bezug unter Z − `bereitschaft.rueckfall_k` fällt.
  - `rest_s`: in `aufheizen` aus der Steigung der letzten 120 s bis Z plus Wartezeit; ohne brauchbare Steigung aus `aufheizen.erwartet_s` minus Laufzeit. In `gruppe` die Restwartezeit. `fortschritt` = 1 − rest_s / (rest_s + bisher vergangen).
  - `aus` bei Zustand `aus`, `start`, `standby`.
- **`bezugsliste` / `bezugszaehler`**: Flanken von `bezug.laeuft` (Status ≥ wahrscheinlich). Dauer bevorzugt aus `bezug.dauer_s`, sonst aus den Flanken. Klasse nach `bezugsklassen.*`: < geste → `geste` (nicht gezählt), < spuelen → `spuelen`, ≤ bezug_bis → `bezug`, sonst `wasser`. ≥ 3 Läufe von 5–15 s innerhalb von 3 min → alle drei `reinigung`. Gezählt werden nur `bezug`. Tageswechsel um 00:00 Ortszeit von N.
- **`aufheizungen`**: Beginn an der Ein-Flanke (`seit_ein_flanke`), Ende bei `bereit` oder Abbruch. Kurven mit 5 s Schritt. `erwartet_s` = Mittel der letzten 5 Vorgänge derselben Art (kalt/warm).
- **`warmhalten`**: mittlere Leistung im Zustand `bereit`, ohne Bezüge und 5 min danach.
- **`fehlertabelle`**: Text aus `fehler` im Protokoll, sonst „Fehler Nr. X (unbekannt)“. **`fehlerflanke`**: Zeitpunkt, an dem `fehler.nummer` von 0 weg wechselte.
- **`wartung`** (`wartung.*`), **`leerlauf`** (`leerlauf.phase`, `leerlauf.rest_s`), **`bootschutz`** (`bootschutz.*`): §11.

## 7. Absichten

Lebenslauf: `ausstehend` → `erledigt` oder `gescheitert` (mit `grund`). Nie optimistisch: Eine Oberfläche zeigt den neuen Zustand erst, wenn `erledigt` kommt, und bis dahin „ausstehend …“.

Verfügbarkeit (N prüft in dieser Reihenfolge; der erste Treffer ist der `grund`):

1. Quelle nicht in `quellen` → „nur am Gerät“ (wenn nur `lokal`) bzw. „nicht für diese Quelle“.
2. Systemstufe < `stufe` → „ab Stufe X (Label)“.
3. Weg unvollständig (`weg_vollstaendig = false` im Protokoll) → „Weg noch unbekannt: <luecke>“; bei Status `geplant` → „kommt mit der Box“.
3s. Keine Sendefreigabe (`verbindung.senden` = `false`): jede Absicht, die etwas zur Maschine schickt → „Senden an die Maschine ist nicht freigegeben“. Interne Absichten gehen weiter.
3a. Sicherer Modus aktiv (Boot-Schutz, §11.3): Absichten aus `web`, `matter`, `homekit`, `zeitplan` und `system` → „Sicherer Modus: nur Anzeige (unter Admin oder am Gerät beenden)“. Bei Quelle `lokal` (Tasten am DWIN) ist alles erlaubt außer `soll_kaffee` und `soll_dampf`. `bootschutz_zuruecksetzen` geht immer.
4. `sperre` aktiv (außer für `sperre` selbst) → „gesperrt“.
5. Zustand passt nicht: `aus` → „Maschine aus“ (außer `ein`); `fehler` → „Fehler aktiv“; `ein` bei Zustand ≠ standby/eco/aus → „läuft schon“.
6. `ein` aus **jeder Quelle außer `lokal`** (also `web`, `homekit`, `matter`, `zeitplan`, `system` und jede künftige Quelle): `fern_ein.modus = frei` (Standard) → kein weiterer Halt, Ein geht ohne Freigabe am Gerät; Modus A (Option) ohne `box.freigabe = scharf` → „Fern-Ein nicht freigegeben (am Gerät freigeben)“; jeder andere Wert → „Fern-Ein abgeschaltet“ (ein Tippfehler im Protokoll schaltet nie frei). Die Absicht `freigabe` meldet im Modus `frei` „nicht nötig: Fern-Ein ist frei“. N prüft das als Ausschluss („nicht lokal“), nie als Liste erlaubter Fernquellen, damit eine neue Quelle die Sperre nicht umgeht.
7. `int`-Wert außerhalb `bereich` → 400 `wert_ungueltig` „Wert außerhalb 40…100 °C“ (kein Eintrag in `laufend`).
7b. Im `bereich`, aber die Maschine nimmt den Wert gerade nicht an → 400 `grenze` „Die Hauptplatine nimmt 110 bis 126 °C an“. Mit eigener Software zählen die Grenzen, die die Hauptplatine zu `soll_kaffee`/`soll_dampf` meldet (Software 1.6: Dampf ab 110 °C, Kaffee ab 85 °C), mit Rockets Software `tasten_bereich` im Protokoll („Rockets Software nimmt 117 bis 126 °C an“). Der wirksame Bereich steht je Sollwert unter `zustand.absichten.<art>.bereich`. Lehnt die Platine erst beim Schreiben ab, endet die Absicht mit `gescheitert`, Grund „außerhalb der Grenzen“.

Ausführung und Bestätigung:

- N arbeitet den `weg` ab (später über B). Bestätigt wird **nur durch Beobachtung**: Die Absicht ist `erledigt`, sobald der Wert aus `ziel` den Zielwert hat (`wert` heißt: der mitgeschickte Wert). Interne Absichten (`intern: true`) sind sofort erledigt.
- Frist: 10 s, bei `ein` 30 s. Danach `gescheitert` mit „keine Bestätigung von der Maschine in 10 s“.
- Eine neue Absicht derselben Art ersetzt eine noch ausstehende (die alte wird `gescheitert`, Grund „ersetzt“).
- Jede Absicht landet im Journal mit Quelle und Ergebnis.
- Die Quelle setzt N, nie der Aufrufer: `POST /api/v1/absicht` ist immer `web` und ignoriert ein Feld `quelle`. Matter-Befehle kommen als Absichten mit Quelle `matter` an (§3, Matter) und durchlaufen dieselbe Prüfung, Schritt 6 eingeschlossen.

## 8. Darstellung (gilt für Web und Display gleich)

- Die Bedienoberfläche zeigt **keine Status-Marker** („≈“, „~“, „wahrscheinlich“), keine Pillen oder Badges und **keine Sperrgründe**. Status und Herkunft eines Werts sieht nur, wer unter Mehr › System › Analyse nachsieht.
- Werte mit Status `belegt` oder `wahrscheinlich` erscheinen normal. Werte mit `hypothese`, `offen` oder `geplant` erscheinen nicht; eine Karte, die nur solche Werte hätte (z. B. Energie, solange `netz.*` geplant ist), gibt es nicht.
- Eine Absicht, die N ablehnt (409) oder die scheitert, meldet sich kurz in Alltagssprache („Geht gerade nicht“, „Die Maschine hat nicht reagiert“). Der `grund` aus der API wird dort nicht angezeigt.
- Fehler zeigen Titel, Text und was zu tun ist (`fehler` im Protokoll, nachgeschlagen über `fehler.nummer`), ohne Knopf. Ein „Fehler quittieren“ gibt es nicht.
- Veraltet: Ist `zustand.ms − wert.ms > 3000` bei gemessenen Werten, wird der Wert grau.
- Keine Verbindung: Kommt 3 s kein Zustand, zeigt die Oberfläche „Keine Verbindung“; `verbindung.maschine = still` zeigt „Maschine meldet sich nicht“.
- `vertrag.art = demo` → dauerhaftes Band „Demo-Werte“.
- Bool-Werte ohne Quelle werden nie als „aus“ gezeigt, sondern als „–“.

## 9. Simulator-Steuerung (`POST /api/v1/sim`, nur Simulator)

| `aktion` | Felder | Wirkung |
|---|---|---|
| `ein` / `aus` / `standby` | – | Netzschalter bzw. Standby im Modell |
| `bezug` | `dauer_s` (Standard 27) | Bezug starten |
| `fehler` | `nummer` (Standard 1) | Fehler auslösen; `nummer: 0` löscht |
| `datenabriss` | `dauer_s` | so lange keine Rahmen (zeigt „Maschine sendet nicht“) |
| `n_pause` | `dauer_s` | N antwortet so lange nicht (zeigt „Keine Daten“ in Web und Display) |
| `naechste_absicht_scheitert` | – | die nächste Absicht wird nicht ausgeführt |
| `zeitraffer` | `faktor` (1…60) | Modellzeit schneller |
| `stufe` | `stufe` | Systemstufe umstellen |
| `szenario` | `name` | feste Ausgangslage: `kalt`, `aufheizen`, `bereit`, `bezug`, `fehler`, `standby`, `aus` |
| `taste` | `code` (1…65535, Standard 1) | Taste am Original-Display: Code steht 1,5 s in VP 1000 (lokale Bedienung, §11.2) |
| `waage` | `lage`, `grund` | nur eigene Platine: nachgemachte Funkwaage. `lage` stellt einen Zustand von `GET /api/v1/waage` (dazu `still`: verbunden, schickt nichts), `null` ist wieder normal; `grund`: ab jetzt zählt das Gewicht im laufenden Bezug nicht mehr |
| `absturz` | `anzahl` (1…10, Standard 1) | so viele unerwartete Neustarts von N hintereinander; die Maschine läuft weiter (§11.3) |

Simulator starten: `python3 werkzeuge/simulator/sim.py [--demo] [--stufe 1a] [--replay <log>] [--zeitraffer 1]`.

## 10. Mitschnitt-Format (Replay)

Aufbau der Zeilen:

```
06:00:00 [1000 ms] M→D RAHMEN 38 B: 5A A5 23 82 10 10 00 00 03 FD 03 FD D8 E0 00 7C 00 00 00 01 00 00 00 05 00 64 00 6A 00 6E 00 70 00 1A 03 E8 59 04 | Schreiben VP 1010: 0000 03FD 03FD D8E0 007C 0000 0001 0000 0005 0064 006A 006E 0070 001A 03E8 [CRC ok]
06:00:00 [1100 ms] D→M RAHMEN 15 B: 5A A5 0C 83 10 00 03 00 00 00 02 00 00 D8 E0 | Daten VP 1000 ×3: 0000 0002 0000 [CRC ok]
----- MARKE #3: ECO an -----
```

- Hex ist ab 64 Byte gekürzt („…“). Die Wörter hinter `|` sind vollständig. Der Replay liest deshalb die Wörter aus dem Text hinter `Schreiben VP xxxx:` bzw. `Daten VP xxxx ×n:`.
- Wiederholungen gleicher Rahmen fehlen im Mitschnitt. Werte gelten bis zur nächsten Änderung.
- Andere Zeilen (`lebt:`, Startmeldungen) werden übersprungen, `MARKE` geht ins Journal.

## 11. Automationen (Wartung, Standby in Stufen, Boot-Schutz)

Umgesetzt im Simulator (`werkzeuge/simulator/wartung.py`, `leerlauf.py`, `bootschutz.py`). N portiert diese Dateien. Ihr Stand liegt in den Einstellungen (Simulator: JSON-Datei, Schlüssel `wartung`, `leerlauf`, `bootschutz`; N: NVS) und übersteht einen Neustart.

### 11.1 Wartungs-Erinnerungen (Stufe 1a, greifen nicht in die Maschine ein)

Einträge stehen im Protokoll unter `wartung` (`art`, `label`, `grundlage`, `regel`, `seit`, `faellig`, `text`).

| `art` | Grundlage | Regel (Standard, 0 = aus) | Werte |
|---|---|---|---|
| `rueckspuelen` | `bezuege`: `bezug.gesamt` − Stand beim letzten Mal | `wartung.rueckspuelen_bezuege` (50) | `wartung.rueckspuelen.seit` (Bezüge), `.faellig` |
| `filter` | `monate`: Kalendermonate ab dem Ortsdatum des letzten Mals | `wartung.filter_monate` (6) | `wartung.filter.seit_tage`, `.faellig` |
| `entkalken` | `monate`, verkürzt nach `wartung.haerte_dh` | `wartung.entkalken_monate` (12), `wartung.haerte_dh` (0 = nicht gesetzt) | `wartung.entkalken.seit_tage`, `.faellig` |

- `intervall` in der API ist der **wirksame** Abstand: Bei `entkalken` verkürzt `wartung.haerte_dh` ihn (0 bis 8 °dH unverändert, 9 bis 14 drei Viertel, 15 bis 21 die Hälfte, ab 22 ein Drittel; kaufmännisch gerundet, mindestens 1). Die eingestellte Regel `wartung.entkalken_monate` selbst bleibt unverändert, `rueckspuelen` und `filter` bleiben, wie sie sind.
- Gespeichert wird je Art nur `{"ms": Zeitpunkt, "gesamt": bezug.gesamt damals}`. Der erste Start setzt den Anker („seit Inbetriebnahme“; im Simulator der Beginn des Vorlaufs). Läuft `bezug.gesamt` zurück, ankert N neu, statt negativ zu zählen. `bezug.gesamt` übersteht einen Neustart (Daten über Neustarts, `firmware/n/LIESMICH.md`), der Zähler „seit Rückspülen“ läuft also weiter.
- Monate: fällig ab Datum + n Monate; der 31. wird im kürzeren Monat zum Monatsletzten (31.08. + 6 → 28.02.).
- Der Status von `wartung.rueckspuelen.*` folgt dem von `bezug.gesamt` (Generator prüft das). Heute `geplant`, also `null`.
- `wartung.faellig` = mindestens ein verwertbarer Eintrag fällig. Dazu Meldung `hinweis` „Wartung fällig: Rückspülen (52 Bezüge), Wasserfilter (seit 183 Tagen)“.
- Kein Matter-Gerät (früher Endpunkt 7): Die Meldung steht in App und Displays.
- Zurücksetzen: interne Absicht `wartung_erledigt` mit Wert `rueckspuelen` | `filter` | `entkalken`, Quellen `lokal`, `web`. Sofort erledigt, Journal „Wartung erledigt: …“.

`GET /api/v1/wartung`:

```json
{"faellig": true, "meldung": "Wartung fällig: Rückspülen (52 Bezüge)",
 "wartungen": [{"art": "rueckspuelen", "label": "Rückspülen", "grundlage": "bezuege", "regel": "wartung.rueckspuelen_bezuege",
                "intervall": 50, "seit": 52, "faellig": true, "faellig_ab": null, "letzte_ms": 1796720400000,
                "verwertbar": true, "text": "…"}, …]}
```

### 11.2 Standby in Stufen (Standard aus)

Beide Stufen sind ab Werk aus (`0`). Eine Stufe sperrt die Automatik nicht: Sie wirkt, sobald N einen Sendeweg hat und die Regel > 0 ist.

Leerlauf = Zeit seit dem Ende der Heizphase (`bereitschaft.phase` wird nach der Ein-Flanke zum ersten Mal `bereit`, spätestens 45 min nach der Ein-Flanke; ab ESP 0.4.17) bzw. seit der letzten **lokalen Bedienung**: Bezug beginnt (`bezug.laeuft` false → true), neuer Tastencode ≠ 0 in VP 1000 vom Original-Display, Berührung am eigenen Display, jede Absicht mit Quelle `lokal`. Tasten, die N selbst einspeist, zählen nicht.

| Leerlauf | Ziel | Absicht (Quelle) |
|---|---|---|
| < `leerlauf.absenken_nach_min` (Standard 0 = aus) | bereit | – |
| ≥ `absenken_nach_min` | abgesenkt | `soll_kaffee` = min(normal, `leerlauf.abgesenkt_kaffee_c` 90), `soll_dampf` = min(normal, `leerlauf.abgesenkt_dampf_c` 117), jeweils im Bereich, den die Maschine annimmt (`system`) |
| ≥ `leerlauf.standby_nach_min` (Standard 0 = aus) | Standby | `standby` (`system`) |

- `absenken_nach_min = 0` oder ≥ `standby_nach_min` (wenn > 0) → keine Absenkstufe. `standby_nach_min = 0` → nie Standby. Beide 0 → keine Absicht.
- Ist die Absenkstufe aus (und kein Plan-Fenster „abgesenkt“), vergisst N gemerkte normale Sollwerte, auch die aus einem gescheiterten Versuch. Sonst würde „wiederherstellen“ bei der nächsten lokalen Bedienung oder Ein-Flanke von selbst Tasten senden.
- Jeder Schritt wird je Leerlauf-Abschnitt höchstens einmal versucht. Scheitert er (§7), steht der Grund im Journal (Art `leerlauf`).
- Bevor N absenkt, speichert es die beobachteten normalen Sollwerte (`leerlauf.normal`). „Abgesenkt“ heißt: Die **beobachteten** Sollwerte liegen darunter. Nie optimistisch.
- Wiederherstellen (`soll_*` = normal, Quelle `system`) bei jeder lokalen Bedienung und an der Ein-Flanke (auch nach Standby oder Neustart von N). Ist normal wieder beobachtet, löscht N die gemerkten Werte.
- Einschalten tut N nie selbst: Der Generator verbietet `system` in den Quellen von `ein`.
- Freigabe: §7 Schritte 1–3 für `soll_kaffee` und `standby` mit Quelle `system`, dazu Boot-Schutz und `sperre`. Sonst Phase `inaktiv` mit Grund, z. B. „Kaffee-Soll: ab Stufe 3 (Komfort: Sollwerte, Homebridge)“.
- Werte: `leerlauf.phase` (`inaktiv` | `bereit` | `abgesenkt`), `leerlauf.rest_s` (bis zur nächsten Stufe, geschätzt).

Zeitfenster der Pläne (`modus` je Plan, fehlt er, gilt `bereit`):

| `modus` | Wirkung |
|---|---|
| `bereit` | Ein wie bisher. Von Ein bis `aus` hält N die normalen Sollwerte, kein Absenken und kein Leerlauf-Standby. Ohne `aus` gibt es kein Fenster |
| `abgesenkt` | Ein wie bisher, im Fenster abgesenkte Sollwerte (Quelle `zeitplan`). Nach lokaler Bedienung normal, nach `absenken_nach_min` wieder abgesenkt. Braucht `aus` (400 sonst). `naechste.text` bekommt „, abgesenkt“ und `naechste.hinweis`, solange `soll_kaffee` für `zeitplan` nicht verfügbar ist |
| `aus` | nur Standby zur `zeit`. Eine Aus-Zeit gibt es dann nicht (400) |

Fenster = [Ein-Zeitpunkt (bei `bereit_um` vorgezogen), `aus`), bei aktivem Zeitplan und nicht abwesend (keine Stufen-Sperre). `bereit` geht vor `abgesenkt`.

`GET /api/v1/plaene` hat zusätzlich:

```json
"leerlauf": {"verfuegbar": true, "grund": null, "phase": "abgesenkt", "ziel": "abgesenkt", "rest_s": 2280,
             "normal": {"kaffee": 96, "dampf": 124}, "fenster": null, "absenken_nach_min": 0, "standby_nach_min": 0,
             "abgesenkt_kaffee_c": 85, "abgesenkt_dampf_c": 110}
```

### 11.3 Boot-Schutz (Spiegel der Firmware)

- Gezählt werden nur **unerwartete** Neustarts von N (ESP-IDF `esp_reset_reason()`: PANIC, INT_WDT, TASK_WDT, WDT, BROWNOUT). Power-on (Maschine am Hauptschalter, N hängt an ihren 5 V) und geplante Neustarts (`admin/neustart`, OTA) zählen nicht.
- Ab `sicherheit.bootschutz_neustarts` (3, nur lesen) in Folge startet N im **sicheren Modus**. Ein Relais gibt es nicht. N bedient die Maschine nur noch so, wie das Display es täte: Anzeige und Tasten des DWIN werden weitergereicht. Automationen, Zeitpläne, Fern-Ein und das Schreiben von Sollwerten sind aus. Web und Matter laufen nur lesend; schreibende API-Aufrufe antworten mit 423 `sicherer_modus`. Siehe §7 Schritt 3a.
- Läuft N `sicherheit.bootschutz_fenster_min` (10, nur lesen) Minuten ohne Neustart, löscht es den Zähler. Gemessen wird Laufzeit seit dem Start, nicht Uhrzeit, weil N beim Start noch keine Netzzeit hat. Die Sperre bleibt bis zum Zurücksetzen.
- Zurücksetzen: interne Absicht `bootschutz_zuruecksetzen` (Quellen `lokal`, `web`; Web unter Admin, das Display kann nur Absichten senden).
- Werte `bootschutz.aktiv`, `bootschutz.neustarts`; Meldung `warnung` „Boot-Schutz: N ist 3-mal in Folge unerwartet neu gestartet. Sicherer Modus: nur Anzeige und Tasten am Display. Beenden unter Admin.“
- `GET /api/v1/system` → `"bootschutz": {"aktiv": false, "neustarts": 1, "grenze": 3, "fenster_min": 10, "seit_ms": null, "laufzeit_s": 64, "stabil_in_s": 536}`.
