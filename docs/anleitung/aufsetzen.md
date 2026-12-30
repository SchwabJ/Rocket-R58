# Flashen und einrichten

Vom ersten Blick in die Maschine bis zum ersten Kaffee. Ein Schritt nach dem anderen, zu fast jedem gibt es ein Bild. Oben rechts im Bild steht immer, ob der Netzstecker gezogen sein muss.

| | Abschnitt | Wo | Rockets Software |
|---|---|---|---|
| 🔍 | [1 Passt deine Maschine?](#1-passt-deine-maschine) · [2 Bereitlegen](#2-bereitlegen) | an der Maschine | läuft weiter |
| 💻 | [3 Rechner einrichten](#3-rechner-einrichten) · [4 ESP und Z1](#4-esp-und-z1) | am Schreibtisch | läuft weiter |
| 🖥️ | [5 Neues Display](#5-neues-display) | an der Maschine | läuft weiter |
| 🔧 | [6 Platine ausbauen](#6-platine-ausbauen) · [7 Den Chip kennenlernen](#7-den-chip-kennenlernen) | am Tisch | noch da |
| ⚡ | [8 Der große Moment](#8-der-große-moment) | am Tisch | **endgültig weg** |
| ☕ | [9 Probe am Tisch](#9-probe-am-tisch) · [10 Einbauen](#10-einbauen) · [11 Einschalten](#11-einschalten) · [12 Fertig machen](#12-fertig-machen) | | |

Bis Ende Abschnitt 7 kannst du jederzeit aufhören. Dann baust du die Platine wieder ein und machst weiter Kaffee wie bisher.

> [!CAUTION]
> - **Es gibt keinen Weg zurück.** Der Chip ist gegen Auslesen gesperrt. Schritt 8.3 löscht Rockets Software für immer, zurück führt nur eine neue Originalplatine.
> - **Lebensgefahr durch 230 V, dazu heiße Kessel unter Druck.** Vor jeder Arbeit an der Maschine: Netzstecker ziehen, 5 Minuten warten, abkühlen und drucklos werden lassen.
> - Die Gewährleistung kann entfallen. Du baust auf eigene Gefahr, es gilt der [Haftungsausschluss](../../HAFTUNG.md).
> - Erprobt an **einer** Maschine. Passt etwas nicht zum Bild: anhalten, weiter bei [13 Wenn etwas nicht klappt](#13-wenn-etwas-nicht-klappt).

**Drei Regeln, die immer gelten:**

1. USB und Netzstecker nie gleichzeitig.
2. Steckt das Kabel an CNP, steckt an der Platine sonst nichts. CNP bekommt 3,3 V, nie gleichzeitig 5 V.
3. Vor jedem USB-Einstecken mit dem CNP-Kabel die Piepser aus [7.3](#73-piepser-vor-jedem-usb).

## 1. Passt deine Maschine?

Netzstecker ziehen, abkühlen lassen, Gehäuse öffnen, vergleichen. **Erst danach bestellen.**

| Das muss da sein | Woran du es erkennst |
|---|---|
| Hauptplatine von Pro.El.Ind | Nummer **A199907279** |
| Chip | Aufdruck **M9S8PA32A** (NXP MC9S08PA32A) |
| großes Touch-Display | DWIN T5, weißer Stecker an **CN5** |
| kleines rundes Display | schwarzer Stecker an **CN9** |
| freie Lötaugen | **CN4**, rechter Rand, Aufschrift „SERIAL“ |
| Programmieranschluss | **CNP**, vier Stifte links vom Chip |
| Wasser | Festwasseranschluss. Der Betrieb mit Wassertank ist nicht erprobt. **Dafür suchen wir Tester:** Hast du eine R58 mit Tank, [melde dich gern](https://github.com/SchwabJ/Rocket-R58/issues/new?title=Tester%3A%20R58%20mit%20Wassertank), am besten mit einem Foto der Hauptplatine. Bitte nicht auf gut Glück aufspielen, wir gehen es zusammen durch |

Unter CN4 liegen R16 und R17. Auf der erprobten Platine fehlten sie und wurden nachgerüstet. Fehlen sie bei dir auch, leg zwei Widerstände bis 1 kΩ dazu, eingelötet werden sie in 6.2.

**Etwas ist anders?** Dann bitte nicht flashen. Schreib ein Issue mit Platinennummer und Chipaufdruck, das hilft auch allen nach dir.

## 2. Bereitlegen

![Bereitlegen](bilder/bereitlegen.jpg)

Teile, Z1-Bestellung und Verkabelung: [nachbauen.md](nachbauen.md). Der **ESP32-C3 SuperMini** schreibt den Chip, der **ESP32-S3-Zero** bleibt später in der Maschine.

## 3. Rechner einrichten

Erprobt auf einem Mac. Linux und Windows sind nicht erprobt, einige Skripte brauchen macOS.

### 3.1 Werkzeuge

Du brauchst [Homebrew](https://brew.sh). Dann im Terminal:

```bash
xcode-select --install
```

```bash
brew install cmake ninja dfu-util node sdcc
```

SDCC muss **4.6.0** sein (`sdcc --version`), andere Fassungen sind nicht geprüft.

ESP-IDF 5.5.6 und esp-matter kommen nach `~/esp`. Das sind mehrere Gigabyte.

```bash
mkdir -p ~/esp && cd ~/esp && git clone -b v5.5.6 --recursive https://github.com/espressif/esp-idf.git && cd esp-idf && ./install.sh esp32s3,esp32c3
```

```bash
cd ~/esp && . esp-idf/export.sh && git clone --depth 1 -b release/v1.6 https://github.com/espressif/esp-matter.git && cd esp-matter && git submodule update --init --depth 1 && cd connectedhomeip/connectedhomeip && ./scripts/checkout_submodules.py --platform esp32 darwin --shallow && cd ../.. && ./install.sh --no-host-tool
```

### 3.2 Projekt holen und ansehen

Lade das Projekt herunter und öffne ein Terminal in seinem Ordner. Alle Befehle ab hier starten dort. Erste Probe, ganz ohne Hardware:

```bash
python3 werkzeuge/simulator/sim.py --demo --stufe 3
```

**Richtig:** Unter http://localhost:8058 öffnet sich die App. Beenden mit Strg+C.

### 3.3 Deine Boards eintragen

Die Werkzeuge bespielen nur Boards, die du eingetragen hast. So landet nie etwas auf dem falschen.

```bash
cp werkzeuge/boards.beispiel werkzeuge/boards.eigen
```

Jetzt **ein** Board an USB stecken und seine Adresse lesen (die erste Hälfte des Befehls schaltet ESP-IDF in diesem Terminal ein):

```bash
. ~/esp/esp-idf/export.sh && python -m esptool --after no_reset read_mac
```

Die Zeile `MAC: …` in `werkzeuge/boards.eigen` eintragen: den SuperMini hinter `C3=`, den Zero hinter `ZERO=`. Die Datei bleibt auf deinem Rechner.

## 4. ESP und Z1

### 4.1 Software bauen

```bash
make -C firmware/original freigabe && make -C firmware/shot_timer abbild && werkzeuge/aufspielen/esp_bauen.sh
```

Prüft und baut die Software für Hauptplatine, kleines Display und ESP. Das dauert je nach Rechner zwischen einer Viertelstunde und einer Stunde. Danach:

```bash
firmware/n/flashen_platine.sh pruefen
```

**Richtig:** „Dateien in Ordnung. Hauptplatine: Version …“

Wer eigene Hilfsskripte neben das Repo legt (persönliche Build- und Flash-Abkürzungen wie `esp_bauen_fix.sh`,
`xiao_bauen.sh`, `ota_flash.py` oder einen Python-3.12-Shim `.py312bin/`), findet hier Platz: sie stehen in
`.gitignore` und bleiben lokal. Ins Repo gehören sie nicht.

### 4.2 Zero flashen

![Zero an den Mac](bilder/zero_usb.jpg)

```bash
firmware/n/flashen_platine.sh
```

**Richtig:** „Hash of data verified“, der Zero startet von selbst.

### 4.3 Zero ins WLAN

![WLAN einrichten](bilder/wlan.jpg)

Danach den Zero mit einem USB-Netzteil dorthin legen, wo er später in der Maschine sitzt, und `rocket.local` am Handy öffnen. **Lädt die Seite dort nicht zügig, erst den Empfang verbessern.** Ohne WLAN gibt es keinen Assistenten, und ohne ihn heizt die Maschine nicht.

### 4.4 Z1 prüfen und löten

![Z1 vor dem Löten](bilder/z1_pruefen.jpg)

![Zero auf die Z1](bilder/zero_loeten.jpg)

![Litzen an die Z1](bilder/z1_litzen.jpg)

### 4.5 Z1 testen

![Z1 testen](bilder/z1_rundlauf.jpg)

Der Zero schickt Daten durch die Z1 und muss sie unverändert zurückbekommen. Erst das Prüfprogramm bauen und aufspielen:

```bash
. ~/esp/esp-idf/export.sh && idf.py -C werkzeuge/z1_probe/esp build && python werkzeuge/z1_probe/z1_probe.py aufspielen
```

Test 1, grün und weiß getrennt:

```bash
python werkzeuge/z1_probe/z1_probe.py ohne
```

Test 2, grün und weiß verdrillt:

```bash
python werkzeuge/z1_probe/z1_probe.py mit
```

**Richtig:** beide Male „BESTANDEN“. Danach die Verbindungen wieder lösen und `firmware/n/flashen_platine.sh` noch einmal laufen lassen, das WLAN bleibt gespeichert.

## 5. Neues Display

Noch läuft Rockets Software, das neue Display arbeitet damit zusammen (erprobt mit einem früheren Displaysatz).

> [!WARNING]
> Auch das lässt sich nicht zurückdrehen: Rockets Displayseiten werden überschrieben.

1. **Fotografiere deine Einstellungen:** Heizkessel, Menü, Kalender. Später stehen sie nirgends mehr. Praktisch zum Vergleich: ein Foto der Manometer, wenn die Maschine heiß ist.
2. **microSD-Karte** mit höchstens 8 GB in den Rechner (das Display braucht FAT32 mit 4096 Byte je Cluster, die wählt macOS nur bis 8 GB von selbst). Mit `diskutil list` ihre Nummer suchen, dann formatieren. **Der Befehl löscht den Datenträger, die Nummer muss stimmen:**

   ```bash
   diskutil eraseDisk FAT32 DWIN MBRFormat /dev/diskN
   ```

3. Displaysatz darauf kopieren:

   ```bash
   cp -R firmware/dwin/rocket/B_T5_eigen/DWIN_SET /Volumes/DWIN/ && dot_clean -m /Volumes/DWIN && rm -rf /Volumes/DWIN/.Spotlight-V100 /Volumes/DWIN/.fseventsd /Volumes/DWIN/.Trashes && diskutil eject /Volumes/DWIN
   ```

4. **Netzstecker ziehen.** Die Karte kommt in den Schacht auf der Rückseite des Displays. Klemmt sie, umdrehen, nie drücken.
5. Netzstecker einstecken, einschalten und warten, bis „END“ dasteht.

![Karte einlesen](bilder/einlesen.jpg)

**Richtig:** Die neue Hauptseite zeigt beide Temperaturen. **Der Dampfkessel muss jetzt voll sein:** Lief die Maschine zuletzt ohne Fehler bis zur Solltemperatur, ist er es. Danach keinen Dampf und kein Heißwasser mehr ziehen, denn die neue Software startet mit der Annahme „Kessel voll“.

## 6. Platine ausbauen

**Netzstecker ziehen, 5 Minuten warten.** Die Maschine ist kalt und drucklos.

### 6.1 Beschriften

Kreppband an jeden Stecker, ein Foto, dann erst abziehen. Am Stecker ziehen, nie an den Adern.

| Stecker | Wo (CN3 oben) | Leicht zu vertauschen |
|---|---|---|
| CN3 | oben, grüne Klemme | |
| CN1 Dampf, CN2 Kaffee | oben rechts | beide rot + weiß |
| CN5 TFT, CN9 OLED | rechts darunter | beide 4-polig |
| CN7 Dampf, CN8 Kaffee | links | schwarz + weiß, schwarz + braun |
| Z3 Netz | unten, große grüne Klemme | führt 230 V |

### 6.2 R16 und R17

**Fehlen sie,** jetzt je einen Widerstand bis 1 kΩ einlöten. Ohne sie erreicht die Z1 den Chip nicht. Weiter erst, wenn 6.3 ihren Wert zeigt.

Bedrahtet wie auf der erprobten Platine stehen dort blanke Beine nah an der 230-V-Seite. Jedes Bein mit zwei Lagen Kapton umwickeln, die Widerstände nach links biegen und festkleben. 8 mm Abstand zum roten Netzteil.

### 6.3 Piepser

![Fünfmal still](bilder/still.jpg)

![Bis zum Chip](bilder/chip.jpg)

### 6.4 Sicherheitsthermostate

Klebt eines der beiden Halbleiterrelais, kann keine Software die Heizung abschalten. Dann schützt nur der Thermostat am Kessel. Prüf deshalb, dass **beide** im Heizkreis liegen: kalt und stromlos, Multimeter auf Ohm (200), eine Spitze an **T1** des linken, eine an **T1** des rechten Relais. Der Weg führt durch beide Thermostate und beide Heizungen.

| Schritt | Richtig |
|---|---|
| Alles dran | rund 75 Ω (erprobte Maschine 74,7 Ω) |
| Eine Fahne am Dampf-Thermostat ab | offen |
| Wieder dran, eine Fahne am Kaffee-Thermostat ab | offen |

Bleibt der Wert beim Abziehen gleich, trennt dieser Thermostat nicht. **Dann hier aufhören.**

## 7. Den Chip kennenlernen

Hier liest und misst der SuperMini nur. Rockets Software bleibt unberührt.

### 7.1 SuperMini vorbereiten

Er hängt allein am Rechner, noch ohne Kabel zur Platine. Fragt ein Programm danach, tippst du `ja`. Drei kleine Programme bauen, dann seinen jetzigen Inhalt sichern:

```bash
. ~/esp/esp-idf/export.sh && for w in bdm_abgleich bdm_schutzprobe bdm_loescher; do idf.py -C werkzeuge/$w/esp -D IDF_TARGET=esp32c3 build || break; done
```

```bash
werkzeuge/bdm_leser/aufspielen.sh c3-sichern
```

```bash
werkzeuge/bdm_abgleich/aufspielen.sh abgleich
```

**Richtig:** „Abgleich aufgespielt, die blaue LED leuchtet.“ Danach USB ab.

### 7.2 Kabel an CNP

![Kabel am SuperMini](../../hardware/anschluss_zero/bilder/kabel_cnp_c3.png)

| CNP | SuperMini |
|---|---|
| 1 (oben) | **3.3** |
| 2 | bleibt frei |
| 3 | **G** |
| 4 (unten) | **10** |

Dazu eine steckbare Brücke zwischen 10 und G. Das Kabel ist kürzer als 15 cm.

### 7.3 Piepser vor jedem USB

![Piepser](bilder/piepser.jpg)

**Jedes Mal, wenn das Kabel neu steckt.** Ein verdrehter Stecker kann den Chip zerstören.

### 7.4 Taktabgleich

Jeder Chip läuft ein wenig anders. Das Programm misst deinen in unter einer Minute und sagt jeden Handgriff an:

```bash
werkzeuge/bdm_abgleich/bdm_abgleich.py
```

**Richtig:** Am Ende stehen eine Zeile, die mit `WERT H1` beginnt, und der Pfad zu einem Beleg `h1-taktabgleich.md`.

1. Mit der Zeile ersetzt du die Zeile `WERT H1` in `firmware/original/hal/pins.def`.
2. Mit dem Beleg ersetzt du `docs/originalplatine/h1-taktabgleich.md`.

Der Wert gilt nur für diesen einen Chip. Bei jedem anderen weigert sich das Löschprogramm.

### 7.5 Schutzprobe

![Schutzprobe](bilder/schutzprobe.jpg)

Sie zeigt, ob der Chip zu retten wäre, falls beim Löschen der Strom ausfällt. USB ab, das Kabel von CNP ab, dann den SuperMini **allein** wieder an USB:

```bash
werkzeuge/bdm_schutzprobe/bdm_schutzprobe.py
```

Das Programm spielt sich selbst auf den SuperMini und sagt dann, wann das Kabel wieder an CNP kommt.

**Richtig:** „ERGEBNIS: aufhebbar“. Alles andere heißt: **nicht löschen.**

Kopiere den Ordner `chip_protokolle` gleich an einen zweiten Ort. Ohne dieses Ergebnis ist später auch die Rettung gesperrt, und wiederholen lässt sich die Probe nur, solange Rockets Software noch da ist. Den Hinweis auf `melden.py` am Ende kannst du übergehen.

### 7.6 Deine Software bauen

Mit deinem Taktwert noch einmal bauen und den Zero damit bespielen. Hängt der Zero noch nicht an der Hauptplatine, geht das wie in 4.2:

```bash
make -C firmware/original freigabe && werkzeuge/aufspielen/esp_bauen.sh && firmware/n/flashen_platine.sh
```

Notiere Version und Prüfsumme aus der Zeile „Dateien in Ordnung“.

## 8. Der große Moment

### 8.1 Löscher aufspielen

![Löscher auf den SuperMini](bilder/loescher.jpg)

```bash
werkzeuge/bdm_loescher/aufspielen.sh loescher
```

### 8.2 Chip ansehen

![Brücke](bilder/bruecke.jpg)

```bash
werkzeuge/bdm_loescher/bdm_loeschen.py ansehen
```

Zeigt die Chipnummer (16 Zeichen) und verändert nichts. Danach, wie angesagt, USB ab.

### 8.3 Dein Ja

![Dein Ja](bilder/ja.jpg)

```bash
werkzeuge/bdm_loescher/bdm_loeschen.py aufspielen CHIPNUMMER
```

Das Programm baut zuerst alles frisch, das dauert ohne Ausgabe wieder genauso lange. Dann sagt es, wann USB und Brücke dran sind. **Bis zu dem Satz, den du eintippst, ist nichts verändert.** Vergleiche Version und Prüfsumme mit 7.6.

> [!CAUTION]
> Mit diesem Satz ist Rockets Software für immer weg. Dieser Weg lief bisher an **einem** Chip. Fällt in den ersten rund 0,2 Sekunden der Strom aus, kann der Chip verloren sein.

### 8.4 Warten

![Warten](bilder/warten.jpg)

**Kommt sie nicht: tu genau, was das Programm sagt.** Verlangt es nichts anderes, alles stecken lassen und denselben Aufruf wiederholen. Sagt es „neu einsteigen“, USB ab, 10 Sekunden warten, Brücke stecken, USB ein, notfalls zehnmal. **Die Platine erst ans Netz, wenn „stimmen Byte für Byte“ dastand.**

### 8.5 Kontrolle

![Kontrolle](bilder/kontrolle.jpg)

```bash
werkzeuge/bdm_loescher/bdm_loeschen.py kontrolle CHIPNUMMER
```

### 8.6 CNP leer machen

![CNP leer](bilder/cnp_leer.jpg)

## 9. Probe am Tisch

Der Netzstecker bleibt gezogen. Die Platine läuft mit 5 V aus dem USB-Netzteil.

### 9.1 Z1 an die Hauptplatine

![Vier Litzen](bilder/vier_litzen.jpg)

![Prüfen](bilder/cn4_z1.jpg)

### 9.2 Display und 5 V

![5-V-Litze](bilder/5v_litze.jpg)

![Tischprobe](bilder/tischprobe.jpg)

### 9.3 Ansehen

![Das muss zu sehen sein](bilder/sehen.jpg)

In der App: **Einstellungen › Technik und Service › Hauptplatine einrichten**. Der Taktabgleich dauert etwa 2 Minuten. Bietet er „Takt korrigieren“ oder „Hauptplatine neu starten“ an, zuerst das tippen.

**Danach USB ab und die 5-V-Litze wieder ablöten.** Kontrolle: rote Spitze am 5V-Stift des Zero, schwarze an CN4 Pin 1, kein Dauerton.

## 10. Einbauen

### 10.1 Stecken

![Platz der Z1](bilder/z1_platz.jpg)

Stecken: CN3, CN1, CN2, CN9, CN5, Z3. **CN7 und CN8 bleiben noch ab** und werden einzeln mit Kreppband umwickelt. Zu allem mit 230 V 8 mm Abstand.

### 10.2 Piepser am Netzstecker

![Netzstecker messen](bilder/netzstecker.jpg)

Danach den Hauptschalter wieder aus.

## 11. Einschalten

### 11.1 Ohne Heizung

![Einschalten](bilder/einschalten.jpg)

Nach rund 6 Sekunden zeigt das Display Werte.

### 11.2 Der Assistent

![Assistent](bilder/assistent.jpg)

Zuerst „Ausgänge freischalten“, dann jeden Ausgang einzeln halten. Kommt vorne gleichmäßig Wasser, ist der Kaffeekessel voll. **Ohne Wasser aus der Brühgruppe wird nicht geheizt.**

Die Fühlerkennlinie stammt von der erprobten Maschine. Zeigen beide Fühler kalt nicht ungefähr die Raumtemperatur, hier aufhören.

### 11.3 Heizungen anstecken

Nur wenn 6.4 bei beiden Thermostaten gut war.

![CN7 und CN8](bilder/cn7_cn8.jpg)

### 11.4 Heizungen zuordnen

![Zuordnen](bilder/zuordnen.jpg)

### 11.5 Erstes Aufheizen

![Aufheizen](bilder/aufheizen.jpg)

Bleib dabei und schau auf die Manometer. Werte der erprobten Maschine bei 96 und 124 °C:

| | Dampfkessel | Kaffee |
|---|---|---|
| während des Bezugs | rund 1,25 bar | rund 10 bar |
| danach | 1,5 bar | 3 bis 4 bar |

**Über 1,6 bar am Dampfkessel: Netzstecker ziehen.** Sonst: erster Kaffee. ☕

## 12. Fertig machen

1. **Kennwort setzen:** Einstellungen › Verbindungen › Kennwort. Ohne Kennwort kann jedes Gerät im Heimnetz die Maschine bedienen und bespielen. Gib sie nie ins Internet frei.
2. **Deine Werte eintragen:** Temperaturen, Zeitplan, Shot-Ziel. Die Fotos aus Schritt 5 helfen.
3. **Apple Home, Home Assistant oder Homebridge** verbinden: [Bedienung](bedienung.md).
4. **Kleines Display.** Es hat einen eigenen Chip und bekommt seine Software einmal vom SuperMini. Auch hier ist Rockets Programm danach weg. Netzstecker gezogen, sein Kabel zur Maschine ab, Brücke 10–G steckt. **CN3 ist anders belegt als CNP:** die Drähte nach diesem Bild neu stecken.

   ![Anschluss CN3 am kleinen Display](../shot_timer/anschluss.jpg)

   ```bash
   firmware/shot_timer/schreiber/schreiben.sh c3
   ```

   Brücke ab, USB bleibt stecken:

   ```bash
   firmware/shot_timer/schreiber/schreiben.sh ansehen && firmware/shot_timer/schreiber/schreiben.sh schreiben
   ```

Aufschrauben musst du danach nicht mehr: Alle weiteren [Updates](updates.md) kommen über WLAN.

**Es läuft?** Erzähl davon in einem Issue: Baujahr, Platinennummer, was anders war. Du bist dann eine der Ersten.

## 13. Wenn etwas nicht klappt

Immer zuerst: Netzstecker ziehen, am Tisch USB ab. **Zwei Ausnahmen:** In 8.4 tust du, was das Programm sagt. Und bei „… wird nicht warm“ bleibt die Maschine erst 30 Minuten am Strom, sonst heizt der Kessel nach dem Einstecken gleich wieder.

| Schritt | Zeichen | Nächster Griff |
|---|---|---|
| 3.3, 4.2 | Board wird nicht gefunden | Kabel lädt nur: anderes USB-C-Kabel. Genau ein Board anstecken |
| 4.2, 7.1 | „erlaubt ist nur …“ oder „Kein ESP32-C3 mit der MAC …“ | Adresse in `werkzeuge/boards.eigen` prüfen, dann das Kabel |
| 4.5 | „NICHT BESTANDEN“ | tun, was die Meldung sagt. Nicht löschen, bevor beide Tests bestanden sind |
| 5 | kein blauer Schirm | Netzstecker ziehen, Karte neu stecken. Sonst Karte neu formatieren |
| 7.3 | eine Zeile stimmt nicht | kein USB. Kabel ab, neu stecken, alle Zeilen neu |
| 7.4 bis 8.5 | „Keine sichere Verbindung“ | USB ab, 10 Sekunden warten, Programm neu starten, Piepser, Brücke, USB ein |
| 7.5 | nicht „aufhebbar“ | nicht löschen. Platine wieder einbauen, Rockets Software ist noch da |
| 8.4 | „Nicht gelöscht, der Chip ist unverändert“ | nichts passiert, denselben Aufruf wiederholen |
| 8.4 | „ABBRUCH“ ohne diesen Satz | der Chip ist unvollständig: tun, was die Meldung sagt, dann denselben Aufruf wiederholen |
| 9.3 | Display dunkel | CN5 prüfen, kürzeres USB-Kabel oder stärkeres Netzteil |
| 9.3 | „Verbindung“ ohne Haken | grün und weiß vertauscht oder Lötstelle offen: Piepser aus 9.1 |
| 11.1 | „Neustart“ (F20) | OK tippen, aus, eine Minute warten, ein |
| 11.1 | Sicherung oder FI löst aus | Netzstecker ziehen, nicht wieder einschalten, Fehler suchen |
| 11.2 | Fühler „defekt“ | CN1 und CN2 prüfen |
| 11.2 | vorne kommt kein Wasser | Hahn und Hebel prüfen. Nicht „Alles geprüft“ tippen |
| 11.4 | der andere Fühler steigt | CN1/CN2 oder CN7/CN8 vertauscht |
| 11.5 | „Heizung schaltet nicht ab“ | **sofort Netzstecker ziehen**, Relais prüfen |
| 11.5 | „… wird nicht warm“ | 30 Minuten am Strom lassen, dann OK tippen. Danach Netzstecker ziehen, Fühler und CN7/CN8 prüfen |
| 11.5 | „… heizt zu schnell“ | Netzstecker ziehen, nicht OK tippen: wahrscheinlich fehlt Wasser im Kessel |

**Meldet sich die Hauptplatine nicht mehr:**

1. **Über WLAN.** Im Chip liegt ein kleiner Lader. In der App unter „Software der Hauptplatine“ neu aufspielen und die Maschine aus- und einschalten, wenn die Seite es sagt.
2. **Über CNP** mit dem SuperMini: Netzstecker ziehen, Platine ausbauen, alle Stecker ab und die vier Litzen an CN4 ablöten. Dann 7.2, 7.3 und 8.1 bis 8.6. Taktabgleich und Schutzprobe entfallen, ihr Ergebnis von damals muss aber noch da sein.
3. **Neue Originalplatine.**
