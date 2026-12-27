<p align="center">
  <img src="docs/readme/2026/banner.png" alt="Rocket R58 mit App, neuem Display, Shot-Timer und Trägerplatine Z1" width="100%">
</p>

<h3 align="center">Deine R58 kann viel mehr. Ab Werk weiß sie es nur nicht.</h3>

<p align="center">
  Eigene Software für die Rocket R58, zum Nachbauen und Mitmachen: eigene Steuerung, App, Apple Home, neue Displays.<br>
  Die Maschine bleibt original, dazu kommt eine Platine, kleiner als eine Streichholzschachtel.
</p>

<p align="center">
  <a href="https://schwabj.github.io/Rocket-R58/demo/"><b>▶ Im Browser ausprobieren</b></a> &nbsp;·&nbsp;
  <a href="docs/anleitung/aufsetzen.md"><b>🔧 Selbst bauen</b></a> &nbsp;·&nbsp;
  <a href="CONTRIBUTING.md"><b>🙌 Mitmachen</b></a>
</p>

<p align="center"><img src="docs/readme/2026/film.webp" alt="Die App in Bewegung: aufheizen mit Restzeit, durchwärmen, Mühle an, Shot bis ins grüne Shot-Ziel" width="100%"></p>

Das Ziel: den Funktionsumfang der R58 aufs Maximum erweitern. Dafür gibt es eine komplette eigene Steuerung. Sie regelt beide Kessel, passt auf die Maschine auf und bringt Funktionen mit, die es an der R58 nie gab.

Kein Konto. Keine Cloud. Keine App aus dem Store. Alles läuft in der Maschine.

## Was deine R58 danach kann

<img src="docs/readme/2026/zeig_morgen.png" alt="Zeitplan und Startseite: Aufstehen, sie ist schon warm" width="100%">

**Wach werden, Kaffee trinken.** Du sagst, wann sie bereit sein soll, sie rechnet aus, wann sie anfangen muss. „Bereit“ heißt dabei wirklich bereit: Erst wenn auch Brühgruppe und Tassen durchgewärmt sind, erscheint die Bohne.

<img src="docs/readme/2026/zeig_shot.png" alt="Shot-Timer am Handy, am großen und am kleinen Display" width="100%">

**Hebel hoch, die Zeit läuft.** Auf beiden Displays und am Handy zugleich. Du legst dein Shot-Ziel einmal fest, etwa 25 bis 30 Sekunden, es gilt überall. Sobald der Shot darin liegt, wird die Zahl grün.

<img src="docs/readme/2026/zeig_waage.png" alt="Bezug mit Waage: Livekurve in der App, Glas mit Ziellinie am großen Display" width="100%">

**Brew by Weight.** Eine Waage unter der Tasse, per WLAN verbunden. Beim Zielgewicht aus deinem Rezept stoppt die Pumpe von selbst. Endet das Rezept nach Gewicht, geht die Waage mit dem Hebel an und nach dem Kaffee selbst wieder aus. Tarieren musst du nichts.

- **Sie kennt das Nachtropfen.** Nach dem Stopp läuft immer noch etwas in die Tasse. Die Maschine rechnet mit dem Durchfluss voraus, stoppt entsprechend früher und lernt aus jedem Bezug, wie viel wirklich nachkam.
- **Alles live.** Gewicht, Durchfluss und Verhältnis als Kurve in der App, ein Glas mit Ziellinie auf dem großen Display, die Gramm auf dem kleinen. Das Ziel verstellst du mitten im Bezug.
- **WLAN weg?** Dann stoppt die Pumpe nach der Zeit aus deinem Rezept, ebenso wenn du die Tasse wegnimmst. Steht im Rezept als Ende nur „Gewicht“, beendest du den Bezug am Hebel.
- **Direktfunk (in Erprobung).** Seit ESP 0.4.8 kann eine umgebaute Waage auch ohne Router direkt zur Maschine funken (ESP-NOW). WLAN, App und Apple Home laufen daneben weiter.
- **Welche Waage?** Eine Half Decent Scale oder eine umgebaute Timemore mit eigener Software, die große im WLAN oder die kleine Nano im Direktfunk. Baupläne für beide liegen im Repo [Timemore-Waage](https://github.com/SchwabJ/Timemore-Waage).

<img src="docs/readme/2026/zeig_ratio.png" alt="Brew Ratio: Blatt „Dosis“ in der App, Ende des Bezugs am großen Display" width="100%">

**Brew Ratio: Das Ziel folgt deiner Dosis.** Neu ab ESP 0.4.14. Du legst im Rezept nur das Verhältnis fest, etwa 1 : 2. Landen heute 18,5 g im Sieb statt 18, zielt die Maschine auf 37 g in der Tasse.

- **Das Display führt dich.** „Start“ antippen, dann sagt es immer genau den nächsten Schritt: Siebträger auflegen, mahlen, wieder auflegen, Hebel hoch. Die zweite Waage geht dafür von selbst an und danach wieder aus. Neu ab ESP 0.4.16, noch nicht mit Kaffee erprobt.
- **Mehrere Siebträger.** Ein Auslauf, zwei Ausläufe, bodenlos: Bis zu sechs trägst du mit Namen und Leergewicht ein. Welcher auf der Waage steht, erkennt die Maschine am Gewicht.
- **Keine zweite Waage?** Dann trägst du die Dosis einfach ein, in der App oder am großen Display.
- **Stand:** Der erste Bezug mit beiden Waagen ist gelungen: 17,5 g im Sieb, Ziel 35 g, 36,6 g in der Tasse.

<img src="docs/readme/2026/display_brew_ratio.png" alt="Großes Display: Start auf der Hauptseite, Siebträger auflegen, mahlen, Kaffee wiegen, Hebel hoch" width="100%">

<img src="docs/readme/2026/zeig_regler.png" alt="App: Anlernen und gemessener Kessel" width="100%">

**Auto-PID: Sie kennt ihre Kessel.** Auf Knopfdruck misst sie, wie schnell jeder Kessel heizt und wie träge er reagiert, und stellt den Regler danach ein. Fünf bis zehn Minuten je Kessel. Danach lernt sie allein weiter, aus jedem Aufheizen und jedem Bezug ab 15 Sekunden.

<img src="docs/readme/2026/zeig_beide.png" alt="App: beide Heizungen zugleich erlauben, daneben die Hauptseite am großen Display" width="100%">

**Beide Kessel auf einmal.** Ab Werk wechseln sich die zwei Heizungen ab. Erlaubst du es, heizen sie zusammen, bis 2.800 W (ab Hauptplatine 1.12). Gut, wenn du beziehst und gleichzeitig Milch schäumst. Schau vorher, was deine Sicherung verträgt.

<img src="docs/readme/2026/zeig_vorbruehen.png" alt="Vorbrühen am großen und am kleinen Display" width="100%">

**Vorbrühen, per Software nachgerüstet.** Pumpe kurz an, Pause, dann der Bezug, beide Zeiten stellst du ein. Das kleine Display zeigt „Vorbrühen“, und die Sekunden zählen erst, wenn der Bezug wirklich läuft (ab Hauptplatine 1.12).

<img src="docs/readme/2026/zeig_muehle.png" alt="Mühle an einer Matter-Steckdose in der App, daneben die Hauptseite mit der Taste der Mühle" width="100%">

**Die Mühle macht mit.** Über eine smarte Steckdose geht sie mit der Maschine an oder erst, wenn alles warm ist, und im Standby wieder aus. Die Besonderheit: Die Maschine ist selbst ein Matter-Controller. Eine Matter-Steckdose koppelst du direkt mit ihr, ohne Hub, ohne Konto und ohne Cloud, und in Apple Home bleibt sie trotzdem. Shelly, Tasmota und Meross gehen auch.

<img src="docs/readme/2026/zeig_kaffee.png" alt="Rezepte und Logbuch in der App" width="100%">

**Dein Kaffee, mit Gedächtnis.** Ein Rezept merkt sich alles zu einer Bohne: Dosis, Ausbeute, Temperatur, Vorbrühen, Shot-Ziel und ob der Bezug von Hand, nach Gewicht, nach Brew Ratio oder nach Zeit endet. Ein Tipp in der App oder am großen Display, und die Maschine steht richtig. Alle Werte lassen sich auch direkt am Display ändern. Jeder Shot landet von selbst im Verlauf. War er gut, wird daraus ein Rezept, das du als Datei mit anderen tauschen kannst.

<img src="docs/readme/2026/zeig_zuhause.png" alt="Sprachbefehl und Werte in Apple Home" width="100%">

**Gehört zum Zuhause.** Apple Home über Matter, dazu MQTT für Home Assistant und ein eigenes Plugin für Homebridge. Mit Kaffeekessel, Dampfkessel und „Bereit“, über MQTT und Homebridge auch „Wartung fällig“.

<img src="docs/readme/2026/zeig_diagnose.png" alt="App: Diagnose mit allen Fühlern und ein Fehler mit Prüfschritten" width="100%">

**Wenn etwas ist, sagt sie, was.** Kein Fehlercode zum Nachschlagen: Zu jedem Fehler stehen Ursache, Prüfschritte zum Abhaken und die aktuellen Messwerte da. Die Diagnose zeigt alle Fühler, Leitungen und Ausgänge live, und das Journal merkt sich auch kurze Eingriffe. Manches meldet sie als Hinweis, bevor es ein Fehler wird, etwa ein undichtes Füllventil.

<img src="docs/readme/2026/zeig_pflege.png" alt="Großes Display: Wartung und geführtes Rückspülen" width="100%">

**Rückspülen ohne Mitzählen.** „Start“ tippen, den Rest sagt das Display an: Hebel hoch, großer Countdown, Hebel runter, Sieb ausspülen. Es steht immer nur da, was gerade dran ist, und das Vorbrühen setzt so lange aus. Dazu Erinnerungen für Wasserfilter und Entkalken. Zum Putzen sperrst du die Tasten.

<img src="docs/readme/2026/zeig_verlauf.png" alt="Verlauf beider Kessel und Stromverbrauch in der App" width="100%">

**Endlich sehen, was passiert.** Beide Kessel im Verlauf, dazu der geschätzte Stromverbrauch in Kilowattstunden und Euro.

<img src="docs/readme/2026/zeig_updates.png" alt="Update der Hauptplatine in der App" width="100%">

**Sie wird mit der Zeit besser.** Neue Software für Hauptplatine, ESP und beide Displays kommt über WLAN. Aufschrauben musst du nur ein einziges Mal.

**Und außerdem:** Kaffee von 40 bis 100 °C (ab 1.12) · Uhr, die sich selbst stellt oder von Hand · Helligkeit für Tag, Nacht und Standby · fünf Sprachen (Deutsch, Englisch, Italienisch, Französisch, Schwedisch) und °C oder °F, einmal eingestellt für App und beide Displays · bar oder psi · Zeitplan mit „Abwesend“ · Kennwort für Einstellungen und Updates.

<details>
<summary><b>Original und heute im direkten Vergleich</b></summary>

<br>

| | Original | Mit eigener Software |
|---|---|---|
| **Einschalten** | Schalter oder Taste, Kalender mit zwei Zeiten je Tag | dazu App, Apple Home (Matter), Homebridge |
| **Bereit** | Temperatur ablesen | Restzeit bis bereit und einstellbares Durchwärmen, damit auch die Brühgruppe heiß ist |
| **Heizen** | Sollwerte für Kaffee und Dampf | dazu Regler, die sich aus Aufheizen und Bezügen selbst nachstellen und ab 1.12 kaum überschwingen, Kaffee bis 100 °C, auf Wunsch beide Heizungen zugleich bis 2.800 W |
| **Vorbrühen** | | Pumpe kurz an, Pause, dann der Bezug, Zeiten am Display und in der App (ab 1.12) |
| **Shot** | Zeit am Display | auf beiden Displays und in der App, mit einem Shot-Ziel für alle, Verlauf und Statistik |
| **Gewicht** | | Funkwaage: Stopp nach Gewicht, Brew Ratio, Zeit oder was zuerst eintritt, lernt das Nachtropfen, Livekurve (ab 1.16) |
| **Dosis** | | Kaffeemehl mit einer zweiten Waage wiegen oder eintragen, das Ziel in der Tasse folgt (ESP ab 0.4.14) |
| **Rezepte** | | bis zu 20: Dosis, Ausbeute, Temperatur, Vorbrühen, Shot-Ziel und Ende des Bezugs in einem, Standardrezept, am Display und in der App anlegen, bearbeiten und löschen, Tauschen per Datei |
| **Mühle** | nicht eingebunden | geht über eine smarte Steckdose mit der Maschine an oder erst, wenn sie durchgewärmt ist, und im Standby aus. Matter direkt, ohne Hub und ohne Cloud |
| **Uhr** | von Hand stellen | stellt sich über das Internet, passend zur Zeitzone, oder von Hand am Display und in der App |
| **Wartung** | | Erinnerungen, Rückspülen Schritt für Schritt mit großem Countdown, Tastensperre zum Putzen |
| **Stromverbrauch** | | Schätzung in der App, mit Kosten |
| **Fehler** | Meldung am Display | Klartext mit Ursache, Prüfschritten und Messwerten, Diagnose aller Fühler, Hinweise vorab, Journal |
| **Displays** | eine Helligkeit | Tag, Nacht und Standby getrennt, für beide Displays |
| **Einheiten** | °C oder °F am Display | °C oder °F gemeinsam für App und Displays, bar oder psi in der App |
| **Sprache** | am Display | fünf Sprachen, eine Einstellung für App und beide Displays |
| **Updates** | keine am Display | Hauptplatine, ESP und beide Displays über WLAN, ohne Aufschrauben |


Verglichen mit der Software, die auf der erprobten Maschine lief.

</details>

Alles im Detail: [Bedienung](docs/anleitung/bedienung.md). Was davon schon an der Maschine läuft und was noch auf sein Aufspielen wartet: [Stand](#stand).

## Ausprobieren ohne Maschine

**[Demo im Browser](https://schwabj.github.io/Rocket-R58/demo/):** Klick dich durch die App und den Touchscreen, ohne etwas zu installieren.

Wer mehr will, startet den Simulator. Er spielt eine ganze R58 nach: Sie heizt, du beziehst, der Verlauf füllt sich. Du brauchst nur Python 3.

```bash
python3 werkzeuge/simulator/sim.py --demo --stufe 3
```

Dann http://localhost:8058 öffnen. Es ist dieselbe App, die auch aus der Maschine kommt. Der Film oben ist damit aufgenommen.

## Bau sie dir selbst

<table>
  <tr>
    <td align="center" width="50%"><img src="docs/readme/2026/z1_schraeg.png" width="100%" alt="Z1 mit ESP32-S3-Zero"><br><sub>Die Z1: 31,6 × 26,6 mm, trägt einen fertigen ESP32-S3-Zero</sub></td>
    <td align="center" width="50%"><img src="docs/readme/hauptplatine_mit_modul.jpg" width="100%" alt="Hauptplatine mit eingebauter Z1"><br><sub>Eingebaut: vier Litzen an einen freien Anschluss. Hier auf den Relais, <a href="docs/anleitung/aufsetzen.md#101-stecken">die Anleitung</a> setzt sie weiter nach oben</sub></td>
  </tr>
</table>

Relais, Fühler, Ventile, Netzteil: alles bleibt, wie Rocket es gebaut hat. Neu sind die Z1, vier Litzen und die Software.

1. **Passt deine Maschine?** Zwei Blicke auf Platine und Stecker, noch bevor du etwas bestellst.
2. **Z1 bestellen und löten.** Die kleinen Bauteile setzt der Fertiger, du lötest das Modul und die Litzen.
3. **Alles am Schreibtisch vorbereiten.** Software bauen, ESP ins WLAN, Displays bespielen. Rockets Steuerung bleibt dabei noch, wie sie ist.
4. **Der große Moment.** Eigene Software auf die Hauptplatine.
5. **Einrichten.** Ein Assistent in der App prüft mit dir jeden Fühler, jedes Ventil und beide Heizungen.
6. **Erster Kaffee.** ☕

### ➜ [Zur Anleitung: flashen und einrichten, Schritt für Schritt](docs/anleitung/aufsetzen.md)

> [!CAUTION]
> **Es gibt keinen Weg zurück.** Der Originalchip ist gegen Auslesen gesperrt. Das erste Aufspielen löscht die Software von Rocket endgültig.
>
> **Nutzung auf eigene Gefahr. Mit Hilfe von KI erstellt.** Alles hier ist ein privates Bastelprojekt ohne jede Gewährleistung, erprobt an genau einer Maschine. Bitte lies vorher den [Haftungsausschluss](HAFTUNG.md).
>
> **Lebensgefahr durch 230 V.** Am Gerät nur mit gezogenem Netzstecker und kalten, drucklosen Kesseln arbeiten. Du baust auf eigene Verantwortung, die Gewährleistung des Herstellers kann entfallen.
>
> **Netzwerk.** Setz ein Kennwort und gib die Maschine nie ins Internet frei.

## Mach mit

Bisher läuft das auf genau einer Maschine. Mit deiner wären es zwei.

- ☕ **Du hast eine R58?** Schau hinein und erzähl, welche Platine drinsteckt. Jeder Baujahr-Vergleich hilft dem Nächsten.
- 💧 **Deine R58 hat einen Wassertank?** Dann suchen wir genau dich. Erprobt ist bisher nur Festwasser, [melde dich als Tester](https://github.com/SchwabJ/Rocket-R58/issues/new?title=Tester%3A%20R58%20mit%20Wassertank).
- 💡 **Du hast eine Idee?** Was sollte eine Espressomaschine noch können? Schreib ein Issue, auch wenn du nicht programmierst.
- 💻 **Du programmierst?** C, JavaScript oder Python: Mit Simulator und Tests entwickelst du am Sofa, ganz ohne Maschine.
- 🔌 **Du magst Hardware?** Platine, Antenne, Sensoren: Schaltplan und Fertigungsdaten liegen offen.
- 🛡️ **Du schaust gern kritisch hin?** Dann bitte auf die [Schutzfunktionen](docs/technik/schutzfunktionen.md). Was fehlt, was ist falsch?

Der Einstieg steht in [CONTRIBUTING.md](CONTRIBUTING.md), der Wegweiser durch alle Dokumente in [docs/README.md](docs/README.md).

## Die neuen Displays

Das große Touch-Display bleibt an seinem Platz und zeigt neue Seiten. Das kleine runde zeigt, was gerade läuft, und die Shot-Zeit.

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_1.png" alt="Seiten des großen Displays: Hauptseite, Shot, Menü, Kalender, Mühle" width="100%"></p>

<p align="center"><img src="docs/readme/2026/display_shots.png" alt="Shots: Rezepte, ein Rezept, Verlauf, ein Shot mit Sternen" width="100%"></p>

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_2.png" alt="Geräte, Großes Display, Region, Uhrzeit, Kleines Display" width="100%"></p>

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_3.png" alt="Temperaturen, Rezept bearbeiten, Ende des Bezugs, Vorbrühen, Standby" width="100%"></p>

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_4.png" alt="Wartung, Rückspülen, Weitere Einstellungen, Tastensperre, WLAN einrichten" width="100%"></p>

<p align="center"><img src="docs/readme/2026/oled_kontaktbogen.png" alt="Anzeigen des kleinen Displays" width="80%"></p>

## Unter der Haube

```mermaid
flowchart LR
    subgraph Netz["Im Heimnetz"]
        A["App im Browser"]
        H["Apple Home · Homebridge<br/>Home Assistant (MQTT)"]
        M["Steckdose der Mühle<br/>(Matter, Shelly, Tasmota, Meross)"]
        W["Waage unter der Tasse<br/>zweite Waage fürs Kaffeemehl"]
    end
    subgraph R58["In der Maschine"]
        E["<b>ESP32-S3 auf Z1</b><br/>App · Regeln · Verlauf · Updates"]
        P["<b>Hauptplatine</b> (Originalchip)<br/>Regler und Schutzfunktionen"]
        D["Großes Display<br/>DWIN DGUS"]
        O["Kleines Display<br/>Shot-Timer"]
        L["Heizungen · Pumpe · Ventile<br/>Fühler · Füllstand"]
    end
    A <--> E
    H <--> E
    E --> M
    W <--> E
    E <-- "CN4" --> P
    P <-- "CN5" --> D
    P --> |CN9| O
    P <--> L
```

**Die Hauptplatine regelt und schützt allein.** Fällt der ESP aus oder das WLAN weg, läuft die Maschine weiter.

| Teil | Was neu aufgespielt ist | Quelle |
|---|---|---|
| **Hauptplatine**, NXP MC9S08PA32A | Regler, Füllen, Bezug, Wächter, Display, eigener Lader für Updates. C mit SDCC, 32 KB Flash | [`firmware/original`](firmware/original/) |
| **ESP32-S3-Zero** auf Z1 | App, API, Matter, MQTT, Verlauf, Waage, Mühle, Update der anderen Teile. ESP-IDF | [`firmware/n`](firmware/n/) |
| **Großes Display**, DWIN T5 | eigene Seiten, Tasten und Symbole, aus einer Beschreibung erzeugt | [`firmware/dwin`](firmware/dwin/) |
| **Kleines Display**, MC9S08PA16A | Zustandsanzeige und Shot-Timer, eigener Lader | [`firmware/shot_timer`](firmware/shot_timer/) |

Werte, Regeln und Grenzen stehen an einer Stelle, in [`protokoll/protokoll.yaml`](protokoll/protokoll.yaml). Daraus entstehen Firmware, Simulator und Displaytexte. Mehr dazu im [Aufbau](docs/technik/aufbau.md).

## Wie wir testen

230 V, zwei Heizungen und ein Druckkessel verzeihen nichts. Jede Fassung läuft deshalb erst am Rechner:

- **Hauptplatine:** Über 90.000 Prüfungen an einem Modell mit zwei Kesseln, dazu 92 Läufe des fertigen Programms in einem Nachbau des Chips. 50 absichtlich eingebaute Fehler müssen dabei auffallen. Jede Freigabe wird zweimal gebaut und muss Byte für Byte gleich sein.
- **ESP:** über 70 Testteile am Rechner und 500 Prüfungen im Simulator, der dieselbe API spricht wie der ESP.
- **Displays:** Ein eigenes Prüfprogramm liest jeden fertigen Satz zurück, bevor er aufs Display darf.

Was die Software abfängt und was nicht, steht offen in [Schutzfunktionen](docs/technik/schutzfunktionen.md). Die wichtigste Grenze: **Klebt ein Heizungsrelais, kann sie das nur melden, nicht abschalten.** Dann hilft nur, den Netzstecker zu ziehen.

## Stand

<!-- Einzige Stelle mit dem aktuellen Stand. Nach jedem Aufspielen hier anpassen. -->

| | |
|---|---|
| **Läuft an der Maschine** | Hauptplatine 1.18, ESP 0.4.18, kleines Display Version 7, großes Display 0.4.13 mit eigener Oberfläche: Vorbrühen, beide Heizungen zugleich (die Dampfheizung läuft beim Milchschäumen durch), Durchwärmen mit Restzeit auf beiden Displays, „Shots“ mit bis zu 20 Rezepten und den 10 neuesten Shots, Rezepte am Display anlegen, bearbeiten und löschen, mit Vorbrühen und womit der Bezug endet, Uhrzeit über das Internet oder von Hand, Mühle an einer Matter-Steckdose, zwei Funkwaagen verbunden, Brew Ratio als Ende des Bezugs, WLAN ohne Stromsparen, solange die Maschine an ist, Menüs „Geräte“ und „Wartung“ mit geführtem Rückspülen, Tastensperre, „Weitere Einstellungen“ mit QR-Code, eigenes WLAN zum Einrichten, Stromverbrauch in der App, MQTT, Kennwort, Updates über WLAN |
| **Gerade in der Erprobung** | Stopp nach Gewicht: Der erste Kaffee damit lief noch über das Ziel hinaus, danach waren es 37,3 g bei Ziel 38 g. Neu und noch nicht erprobt: Ab „Hebel runter“ zählt die Waage nicht mehr mit. Brew Ratio mit zwei Waagen: Der erste Bezug ergab 36,6 g bei Ziel 35 g. Neu und noch nicht erprobt: der geführte Ablauf am großen Display mit mehreren Siebträgern. Er ist aufgespielt. Direktfunk zur Waage: verbunden, der Dauertest steht noch aus. Neu: Mit „Hebel hoch“ nullt sich eine Waage am Direktfunk selbst. Das geführte Rückspülen ist aufgespielt, an der Maschine aber noch nicht durchgespielt |
| **Geplant** | Druck an der Brühgruppe messen und Druckprofile · Rezepte, die aus Bohnenmenge, Ausbeute und Zeit lernen und Mahlgrad oder Menge vorschlagen · überarbeitete Trägerplatine · ESP32 mit äußerer Antenne (Seeed XIAO ESP32-S3) |
| **Bekannter Fehler** | Nach kurzem Aus und Ein bleibt der ESP32-S3-Zero manchmal beim Start hängen: keine App, kleines Display ohne Daten. Kaffee und Dampf laufen weiter. **Abhilfe:** ausschalten, 10 Sekunden warten, einschalten. Er hängt, bevor unsere Software läuft, die Ursache liegt sehr wahrscheinlich an der Beschaltung des Moduls. Eine Trägerplatine mit Entladewiderstand und der XIAO werden als Lösung erprobt |

Erprobt an **genau einer Maschine**: Rocket R58 (R Cinquantotto) mit Festwasser, USB-Display und der Hauptplatine A199907279 von Pro.El.Ind. Die Kennlinien der Temperaturfühler stammen aus Messungen an ihr. Andere Baujahre müssen erst geprüft werden.

## Lizenz

**Privat nachbauen, ändern und teilen: gern. Damit Geld verdienen: nein.** Das gilt auch für den Verkauf von Platinen und fertigen Modulen.

- Software: [PolyForm Noncommercial 1.0.0](LICENSE)
- Platinen, Anleitungen und Bilder: [CC BY-NC-SA 4.0](LICENSE-CC-BY-NC-SA-4.0)
- Schriften und andere Fremdteile: [NOTICE](NOTICE)

**Von Rockets Software ist nichts enthalten.** Der Originalchip ist gegen Auslesen gesperrt, unsere Software ist neu geschrieben.

---

<p align="center"><sub>Privates Projekt ohne Verbindung zu Rocket Espresso. „Rocket“ und „R58“ beschreiben nur die Maschine. Bilder der App stammen aus dem Simulator, Bilder der Displays aus den erzeugten Dateien, die Werte darin sind Beispiele.</sub></p>
