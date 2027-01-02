<p align="center">
  <img src="docs/readme/2026/banner.png" alt="Rocket R58 mit App, neuem Display, Shot-Timer und Trägerplatine Z1" width="100%">
</p>

<h3 align="center">Deine R58 kann viel mehr. Ab Werk weiß sie es nur nicht.</h3>

<p align="center">
  Eigene Software für die Rocket R58, zum Nachbauen und Mitmachen: eigene Steuerung, App, Apple Home, neue Displays.<br>
  Die Hardware bleibt original, dazu kommt eine Platine, kleiner als eine Streichholzschachtel.
</p>

<p align="center">
  <a href="https://schwabj.github.io/Rocket-R58/demo/"><b>▶ Im Browser ausprobieren</b></a> &nbsp;·&nbsp;
  <a href="docs/anleitung/aufsetzen.md"><b>🔧 Selbst bauen</b></a> &nbsp;·&nbsp;
  <a href="https://github.com/SchwabJ/Rocket-R58/wiki"><b>📖 Wiki</b></a> &nbsp;·&nbsp;
  <a href="CONTRIBUTING.md"><b>🙌 Mitmachen</b></a>
</p>

<p align="center"><sub>⚠️ In der Maschine liegen 230 V an, und die Originalsoftware geht beim Umbau endgültig verloren. Vor dem Bauen <a href="HAFTUNG.md">bitte lesen</a>.</sub></p>

<p align="center"><img src="docs/readme/2026/film.webp" alt="Die App in Bewegung: aufheizen mit Restzeit, durchwärmen, Mühle an, Shot bis ins grüne Shot-Ziel" width="100%"></p>

**Kein Konto. Keine Cloud. Keine App aus dem Store.** Eine komplette eigene Steuerung regelt beide Kessel, passt auf die Maschine auf und bringt Funktionen mit, die es an der R58 nie gab. Alles läuft in der Maschine.

## Was deine R58 danach kann

<img src="docs/readme/2026/zeig_morgen.png" alt="Zeitplan und Startseite: Aufstehen, sie ist schon warm" width="100%">

**Wach werden, Kaffee trinken.** Du sagst, wann sie bereit sein soll, sie rechnet aus, wann sie anfangen muss. „Bereit“ heißt wirklich bereit: Erst wenn auch Brühgruppe und Tassen durchgewärmt sind, erscheint die Bohne.

<img src="docs/readme/2026/zeig_waage.png" alt="Bezug mit Waage: Livekurve in der App, Glas mit Ziellinie am großen Display" width="100%">

**Brew by Weight.** Beim Zielgewicht aus deinem Rezept stoppt die Pumpe von selbst. Die Waage unter der Tasse geht mit dem Hebel an und danach wieder aus, tarieren musst du nichts. Die Maschine rechnet das Nachtropfen ein und lernt es aus jedem Bezug. Fällt der Funk zur Waage aus, läuft der Bezug weiter. Bei „Brew Ratio“ und „Was zuerst eintritt“ endet er dann nach der Zeit aus dem Rezept, bei „Gewicht“ mit dem Hebel.

<img src="docs/readme/2026/zeig_ratio.png" alt="Brew Ratio: Blatt „Dosis“ in der App, Ende des Bezugs am großen Display" width="100%">

**Brew Ratio: Das Ziel folgt deiner Dosis.** Du legst nur das Verhältnis fest, etwa 1 : 2. Landen heute 18,5 g im Sieb statt 18, zielt die Maschine auf 37 g in der Tasse. „Start“ antippen, und das Display führt dich Schritt für Schritt: Siebträger auflegen, mahlen, wieder auflegen, Hebel hoch. Welcher deiner Siebträger auf der Waage steht, erkennt sie am Gewicht.

<img src="docs/readme/2026/display_brew_ratio.png" alt="Großes Display: Start auf der Hauptseite, Siebträger auflegen, mahlen, Kaffee wiegen, Hebel hoch" width="100%">

<img src="docs/readme/2026/zeig_regler.png" alt="App: Anlernen und gemessener Kessel" width="100%">

**Auto-PID: Sie kennt ihre Kessel.** Auf Knopfdruck misst sie, wie schnell und wie träge jeder Kessel heizt, und stellt den Regler danach ein. Fünf bis zehn Minuten je Kessel. Danach lernt sie allein weiter.

<img src="docs/readme/2026/zeig_muehle.png" alt="Mühle an einer Matter-Steckdose in der App, daneben die Hauptseite mit der Taste der Mühle" width="100%">

**Die Mühle macht mit.** Über eine smarte Steckdose geht sie mit der Maschine an, erst wenn alles warm ist oder nur zum Mahlen. Die Maschine ist selbst ein Matter-Controller: Eine Matter-Steckdose koppelst du direkt mit ihr, ohne Hub, ohne Konto und ohne Cloud. Shelly, Tasmota und Meross gehen auch.

<img src="docs/readme/2026/zeig_kaffee.png" alt="Rezepte und Logbuch in der App" width="100%">

**Dein Kaffee, mit Gedächtnis.** Ein Rezept merkt sich alles zu einer Bohne: Dosis, Ausbeute, Temperatur, Vorbrühen, Shot-Ziel und wann der Bezug endet. Ein Tipp in der App oder am Display, und die Maschine steht richtig. Jeder Shot landet von selbst im Verlauf.

<img src="docs/readme/2026/zeig_zuhause.png" alt="Sprachbefehl und Werte in Apple Home" width="100%">

**Gehört zum Zuhause.** Apple Home über Matter, MQTT für Home Assistant und ein eigenes Plugin für Homebridge.

<img src="docs/readme/2026/zeig_diagnose.png" alt="App: Diagnose mit allen Fühlern und ein Fehler mit Prüfschritten" width="100%">

**Wenn etwas ist, sagt sie, was.** Zu jedem Fehler stehen Ursache, Prüfschritte zum Abhaken und die aktuellen Messwerte da. Manches meldet sie, bevor es ein Fehler wird, etwa ein undichtes Füllventil.

<img src="docs/readme/2026/zeig_pflege.png" alt="Großes Display: Wartung und geführtes Rückspülen" width="100%">

**Rückspülen ohne Mitzählen.** „Start“ tippen, den Rest sagt das Display an. Dazu Erinnerungen für Wasserfilter und Entkalken, und zum Putzen sperrst du die Tasten.

<img src="docs/readme/2026/zeig_updates.png" alt="Update der Hauptplatine in der App" width="100%">

**Sie wird mit der Zeit besser.** Neue Software für Hauptplatine, ESP und beide Displays kommt über WLAN. Aufschrauben musst du nur ein einziges Mal.

<details>
<summary><b>Und noch mehr</b>: Shot-Timer, beide Kessel zugleich, Vorbrühen, Stromverbrauch</summary>

<br>

<img src="docs/readme/2026/zeig_shot.png" alt="Shot-Timer am Handy, am großen und am kleinen Display" width="100%">

**Hebel hoch, die Zeit läuft.** Auf beiden Displays und am Handy zugleich. Liegt der Shot in deinem Ziel, wird die Zahl grün.

<img src="docs/readme/2026/zeig_beide.png" alt="App: beide Heizungen zugleich erlauben, daneben die Hauptseite am großen Display" width="100%">

**Beide Kessel auf einmal.** Ab Werk wechseln sich die zwei Heizungen ab. Erlaubst du es, heizen sie zusammen, bis 2.800 W. Schau vorher, was deine Sicherung verträgt.

<img src="docs/readme/2026/zeig_vorbruehen.png" alt="Vorbrühen am großen und am kleinen Display" width="100%">

**Vorbrühen, per Software nachgerüstet.** Pumpe kurz an, Pause, dann der Bezug. Beide Zeiten stellst du ein.

<img src="docs/readme/2026/zeig_verlauf.png" alt="Verlauf beider Kessel und Stromverbrauch in der App" width="100%">

**Endlich sehen, was passiert.** Beide Kessel im Verlauf, dazu der geschätzte Stromverbrauch in Kilowattstunden und Euro.

**Und außerdem:** Kaffee von 40 bis 100 °C · Uhr, die sich selbst stellt · Displays, die sich ohne Bedienung abdunkeln · [Lecksensor](docs/anleitung/bedienung.md#lecksensor) aus zwei Kontakten · Akkuwarnung für beide Waagen · fünf Sprachen, °C oder °F, bar oder psi · Zeitplan mit „Abwesend“ · Kennwort für Einstellungen und Updates

</details>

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
| **Mühle** | nicht eingebunden | geht über eine smarte Steckdose mit der Maschine an, erst wenn sie durchgewärmt ist oder nur zum Mahlen, und im Standby aus. Matter direkt, ohne Hub und ohne Cloud |
| **Uhr** | von Hand stellen | stellt sich über das Internet, passend zur Zeitzone, oder von Hand am Display und in der App |
| **Wartung** | | Erinnerungen, Rückspülen Schritt für Schritt mit großem Countdown, Tastensperre zum Putzen |
| **Stromverbrauch** | | Schätzung in der App, mit Kosten |
| **Fehler** | Meldung am Display | Klartext mit Ursache, Prüfschritten und Messwerten, Diagnose aller Fühler, Hinweise vorab, Journal |
| **Displays** | eine Helligkeit | Tag, Nacht und Standby getrennt, für beide Displays, dunkeln ohne Bedienung ab |
| **Einheiten** | °C oder °F am Display | °C oder °F gemeinsam für App und Displays, bar oder psi in der App |
| **Sprache** | am Display | fünf Sprachen, eine Einstellung für App und beide Displays |
| **Updates** | keine am Display | Hauptplatine, ESP und beide Displays über WLAN, ohne Aufschrauben |


Verglichen mit der Software, die auf der erprobten Maschine lief.

</details>

Alles im Detail: [Bedienung](docs/anleitung/bedienung.md) und [Wiki](https://github.com/SchwabJ/Rocket-R58/wiki). Was davon schon an der Maschine läuft: [Stand](#stand).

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
    <td align="center" width="50%"><img src="docs/readme/hauptplatine_mit_modul.jpg" width="100%" alt="Hauptplatine mit eingebauter Z1"><br><sub>Eingebaut: vier Litzen an einen freien Anschluss. <b>Diesen Platz bitte nicht nachmachen:</b> An den Relais liegen 230 V. <a href="docs/anleitung/aufsetzen.md#101-stecken">Die Anleitung</a> setzt sie auf das freie Feld weiter oben</sub></td>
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

Der Einstieg steht in [CONTRIBUTING.md](CONTRIBUTING.md), der Wegweiser durch alle Dokumente in [docs/README.md](docs/README.md) und im [Wiki](https://github.com/SchwabJ/Rocket-R58/wiki).

## Die neuen Displays

Das große Touch-Display bleibt an seinem Platz und zeigt neue Seiten. Das kleine runde zeigt, was gerade läuft, und die Shot-Zeit.

📐 **Soll das große Display fest sitzen und dich ansehen?** Dafür gibt es den [Displayhalter](https://github.com/SchwabJ/Rocket-R58-Displayhalter) zum Ausdrucken, geneigt auf deine Augenhöhe.

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_1.png" alt="Seiten des großen Displays: Hauptseite, Shot, Bezug mit Waage, Menü, Kalender" width="100%"></p>

<p align="center"><img src="docs/readme/2026/display_shots.png" alt="Shots: Rezepte, ein Rezept, Verlauf, ein Shot mit Sternen" width="100%"></p>

<details>
<summary><b>Alle Seiten ansehen</b></summary>

<br>

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_2.png" alt="Geräte, Großes Display, Region, Uhrzeit, Kleines Display" width="100%"></p>

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_3.png" alt="Temperaturen, Rezept bearbeiten, Ende des Bezugs, Aufheizen, Standby" width="100%"></p>

<p align="center"><img src="docs/readme/2026/display_kontaktbogen_4.png" alt="Wartung, Rückspülen in zwei Schritten, Weitere Einstellungen, Tastensperre" width="100%"></p>

</details>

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
- **ESP:** über 70 Testteile am Rechner und über 700 Prüfungen im Simulator, der dieselbe API spricht wie der ESP.
- **Displays:** Ein eigenes Prüfprogramm liest jeden fertigen Satz zurück, bevor er aufs Display darf.

Was die Software abfängt und was nicht, steht offen in [Schutzfunktionen](docs/technik/schutzfunktionen.md). Die wichtigste Grenze: **Klebt ein Heizungsrelais, kann sie das nur melden, nicht abschalten.** Dann hilft nur, den Netzstecker zu ziehen.

## Stand

<!-- Einzige Stelle mit dem aktuellen Stand. Nach jedem Aufspielen hier anpassen. -->

**Läuft an der Maschine:** Hauptplatine 1.21, ESP 0.4.29, großes Display 0.4.25, kleines Display Version 7

| | |
|---|---|
| **Im Alltag erprobt** | Regler und Anlernen beider Kessel, beide Heizungen zugleich, Zeitplan, Durchwärmen, Shot-Ziel, Rezepte und Verlauf, Mühle an einer Matter-Steckdose, Stromverbrauch, Updates über WLAN |
| **Mit ersten Kaffees erprobt** | Stopp nach Gewicht und Brew Ratio mit zwei Waagen (Ziel 35 g, in der Tasse 36,6 g), geführter Ablauf am großen Display |
| **Neu, noch nicht im Alltag erprobt** | Displays dunkeln ab, Lecksensor und Tanksonde, Akkuwarnung der Waagen, mehrere Siebträger von selbst erkennen, geführtes Rückspülen, Direktfunk zur Waage. MQTT und das Plugin für Homebridge sind nur am Rechner geprüft |
| **Geplant** | Druck messen und Druckprofile fahren · elektrische Brühgruppe statt Hebel · überarbeitete Trägerplatine, auch für den Seeed XIAO ESP32-S3 mit äußerer Antenne |
| **Bekannter Fehler** | Nach kurzem Aus und Ein bleibt der ESP32-S3-Zero manchmal beim Start hängen: keine App, kleines Display ohne Daten. Kaffee und Dampf laufen weiter. **Abhilfe:** ausschalten, 10 Sekunden warten, einschalten |

Erprobt an **genau einer Maschine**: Rocket R58 (R Cinquantotto) mit Festwasser, USB-Display und der Hauptplatine A199907279 von Pro.El.Ind. Die Kennlinien der Temperaturfühler stammen aus Messungen an ihr. Andere Baujahre müssen erst geprüft werden.

## Drei Projekte, ein Kaffee

<table>
  <tr>
    <td width="33%" valign="top"><img src="docs/readme/2026/trio_rocket.jpg" alt="Rocket R58: Eigene Software für die Espressomaschine, mit App und neuen Seiten für die Displays." width="100%"><br><b>Rocket R58</b> · dieses Repo<br><sub><b>Das Hirn.</b> Eigene Software für die Espressomaschine, mit App und neuen Seiten für die Displays.</sub></td>
    <td width="33%" valign="top"><a href="https://github.com/SchwabJ/Timemore-Waage"><img src="docs/readme/2026/trio_waage.jpg" alt="Timemore-Waage: Sagt der Maschine per Funk, wann der Kaffee fertig ist." width="100%"></a><br><a href="https://github.com/SchwabJ/Timemore-Waage"><b>Timemore-Waage</b></a> · <a href="https://schwabj.github.io/Timemore-Waage/">Webseite</a><br><sub><b>Das Gewicht.</b> Sagt der Maschine per Funk, wann der Kaffee fertig ist.</sub></td>
    <td width="33%" valign="top"><a href="https://github.com/SchwabJ/Rocket-R58-Displayhalter"><img src="docs/readme/2026/trio_halter.jpg" alt="Displayhalter: Hält das große Display fest an der Maschine, auf deiner Augenhöhe." width="100%"></a><br><a href="https://github.com/SchwabJ/Rocket-R58-Displayhalter"><b>Displayhalter</b></a> · <a href="https://schwabj.github.io/Rocket-R58-Displayhalter/">Webseite</a><br><sub><b>Der Platz.</b> Hält das große Display fest an der Maschine, auf deiner Augenhöhe.</sub></td>
  </tr>
</table>

Jedes geht auch für sich allein. Zusammen stoppt die Maschine bei deinem Zielgewicht, und du siehst dabei gerade aufs Display.

## Lizenz

**Privat nachbauen, ändern und teilen: gern. Damit Geld verdienen: nein.** Das gilt auch für den Verkauf von Platinen und fertigen Modulen.

- Software: [PolyForm Noncommercial 1.0.0](LICENSE)
- Platinen, Anleitungen und Bilder: [CC BY-NC-SA 4.0](LICENSE-CC-BY-NC-SA-4.0)
- Schriften und andere Fremdteile: [NOTICE](NOTICE)

**Von Rockets Software ist nichts enthalten.** Der Originalchip ist gegen Auslesen gesperrt, unsere Software ist neu geschrieben.

---

<p align="center"><sub>Privates Projekt ohne Verbindung zu Rocket Espresso. „Rocket“ und „R58“ beschreiben nur die Maschine. Bilder der App stammen aus dem Simulator, Bilder der Displays aus den erzeugten Dateien, die Werte darin sind Beispiele.</sub></p>
