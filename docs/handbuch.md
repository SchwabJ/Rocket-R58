# Handbuch

Rocket R58 mit eigener Software auf der Originalplatine.

## Überblick

Die Hauptplatine von Rocket bleibt in der Maschine und bekommt eigene Software. Dazu kommt ein kleiner ESP für WLAN, App und Apple Home.

- **Hauptplatine:** heizt, pumpt, füllt und schützt. Sie entscheidet allein, auch wenn ESP oder Display fehlen.
- **Großes Display:** Bedienung im Aufbau wie bei Rocket, dazu Aufheizen, Shots mit Rezepten (dort auch das Vorbrühen), Geräte (mit Waage und Mühle) und Wartung.
- **Kleines Display:** Zustand der Maschine und Shot-Zeit.
- **ESP:** App im Browser, Apple Home, Kalender, Verlauf, Mühle, Diagnose und Updates.
- **Klebt ein Heizungsschalter**, kann die Platine die Heizung nicht abschalten, nur melden. Dann schützen die Sicherheitsthermostate an beiden Kesseln, und du ziehst den Netzstecker.

## Verkabelung

An der Hauptplatine nur arbeiten, wenn der Netzstecker gezogen ist. Rechts auf der Platine liegen 230 V.

| Anschluss | Was daran kommt |
|---|---|
| CN5 | Display, wie bisher |
| CN4 | ESP, dauerhaft: Pol 1 = 5 V, Pol 2 = Platine sendet, Pol 3 = Platine empfängt, Pol 4 = Masse. Immer über den Pegelwandler |
| CNP | nur zum ersten Aufspielen und zur Rettung am Tisch. In der Maschine immer leer |
| CN1 / CN2 | Fühler Dampf / Fühler Kaffee |
| CN7 / CN8 | Heizung Dampf / Heizung Kaffee |
| CN9 | kleines Display (Shot-Timer), wie bisher. Es braucht einmal eigene Software |

- CN1 und CN2 haben gleiche Stecker, CN7 und CN8 auch. Vor dem Abziehen beschriften.
- CN10 neben CN4 sieht genauso aus. Dort nichts anlöten.
- Die blanken Drähte an R16 und R17 beim Ausbau isolieren und vom roten Netzteil wegbiegen.
- USB am ESP und Netzstecker nie gleichzeitig.

## Erstes Aufspielen

Einmalig, am Tisch, mit ausgebauter Platine. **Dabei wird Rockets Software endgültig gelöscht, es gibt keinen Weg zurück.** [Flashen und einrichten](anleitung/aufsetzen.md) führt mit Bildern durch jeden Griff.

- **Womit:** nur mit dem ESP32-C3 SuperMini am Mac. Dort ist die Brücke gebaut. Der ESP in der Maschine hat damit nichts zu tun.
- **Vorher nötig:** Trägerplatine geprüft, WLAN am Einbauplatz, beide Sicherheitsthermostate im Heizkreis nachgewiesen, Schutzprobe am Chip bestanden.
- **CNP:** nur bei gezogenem Netzstecker, alle anderen Stecker ab, an CN4 hängt nichts. Vor jedem USB die Piepser aus der Anleitung.
- **Danach:** CNP leer machen, Probe am Tisch, einbauen. CN7 und CN8 erst stecken, wenn der Einrichtungsassistent es sagt.

Bricht es ab: nichts umstecken und denselben Aufruf noch einmal starten. Fällt genau beim Löschen der Strom aus, kann der Chip verloren sein.

## Einrichtungsassistent

Vor der Einrichtung heizt und füllt die Maschine nichts. Am Display steht dann „Einrichtung nicht abgeschlossen“. In der App unter Einstellungen › Technik und Service „Hauptplatine einrichten“ öffnen, die Maschine muss kalt sein.

1. **Verbindung zur Platine:** Der ESP erreicht die Hauptplatine.
2. **Takt abgleichen:** misst zwei Minuten. Eine Korrektur gilt nach dem Neustart.
3. **Display:** Das Display antwortet.
4. **Temperaturfühler:** Beide zeigen etwa Raumtemperatur.
5. **Tank, Sonde und Hebel:** Der Hebel wechselt in der Anzeige zwischen oben und unten.
6. **Ausgänge:** Pumpe, Kesselventil und Festwasserventil einzeln halten und hinhören. Loslassen schaltet ab.
7. **Heizungen zuordnen:** Erst ausschalten, Netzstecker ziehen, CN7 und CN8 stecken, wieder einschalten. Dann heizt jede Heizung höchstens 10 Sekunden, und der passende Fühler muss steigen.
8. **Erstes Aufheizen:** Dabeibleiben, bis beide Kessel warm sind.

Fühler, Wasser, Ausgänge und Zuordnung lassen sich nicht überspringen.

| Ergebnis beim Zuordnen | Was es heißt |
|---|---|
| richtig | Die Maschine ist zum Heizen freigegeben |
| vertauscht | Es steigt der falsche Fühler. Netzstecker ziehen, CN7 und CN8 oder CN1 und CN2 tauschen, neu starten |
| wird nicht warm | Eine Heizung tut nichts. Netzstecker ziehen, Stecker und Sicherungen prüfen |
| zu heiß | Ein Kessel hat 90 °C oder mehr. Abkühlen lassen, dann neu starten |

## Bedienung an der Maschine

- **Ein und Standby:** am großen Display. Ganz stromlos ist die Maschine erst mit gezogenem Netzstecker.
- **Bezug:** Hebel hoch startet, Hebel runter stoppt. Stand der Hebel beim Einschalten schon oben, erst einmal nach unten legen.
- **Temperaturen:** im Menü unter Heizkessel. Kaffee 40 bis 100 °C (vor Hauptplatine 1.12 bis 98 °C), Dampf 40 bis 126 °C. Dort lässt sich auch der Dampfkessel abschalten.
- **ECO:** im Menü, ab Werk aus. 90 Minuten nach dem letzten Bezug oder der letzten Bedienung geht die Maschine in Standby. Hebel hoch und wieder runter schaltet sie ein. Das geht nur aus diesem Standby, nicht nach dem Ausschalten von Hand.
- **Nach dem letzten Kaffee:** Erst werden die Kessel kühler gehalten („Absenken nach“), später gehen die Heizungen aus („Standby nach“). Einstellen: App › Einstellungen › Temperaturen und Eco. Beispiel: absenken nach 30 Minuten auf 90 °C, Standby nach 60. „Aufwärmen“ am großen Display oder in der App und der Hebel holen die volle Temperatur zurück, die Taste Ein/Aus links daneben schickt die Maschine direkt in den Standby. Vor dem nächsten Kaffee kurz tippen und warten, sonst startet er noch zu kühl. Ab Werk wird nicht abgesenkt, Standby nach 120 Minuten.
- **Uhr:** läuft am Display mit der Knopfzelle weiter. Mit Internet stellt sie sich selbst, von Hand geht es unter Menü › Region › Uhrzeit.
- **Kalender:** nur mit ESP. Ohne ihn erscheint „nur mit WLAN-Modul“.
- **Bohne:** Sie erscheint, wenn die ganze Maschine durchgewärmt ist.
- **Fehler:** erscheinen mit Namen und Hinweis. OK quittiert, sobald die Ursache weg ist.

Spülprogramm und Entkalkprogramm gibt es auf der Originalplatine nicht.

## Vorbrühen

Ab Hauptplatine 1.12. Die Pumpe läuft kurz an und macht eine Pause, dann beginnt der Bezug. So wird das Kaffeemehl vorher feucht.

- **Einschalten am großen Display** (die eigene Menüzeile ist mit ESP 0.4.9 und neuem Displaysatz entfallen): im Rezept unter Menü › Shots › Rezept antippen › Bearbeiten. Ist kein Rezept aktiv, geht es über „Ohne Rezept“ › Bearbeiten und gilt direkt an der Maschine. Ab Werk ist es aus.
- **Einschalten in der App:** unter Kaffee › Vorbrühen. Die Zeile gibt es nur, wenn kein Rezept aktiv ist, sonst stellst du es im Rezept ein.
- **Pumpe an:** 0,5 bis 8 Sekunden, ab Werk 2.
- **Pause:** 0,5 bis 10 Sekunden, ab Werk 3.

Mit einer Hauptplatine ab 1.12 steht während des Vorbrühens in der App und auf dem kleinen Display (ab Version 4) „Vorbrühen“, am großen Display zählt eine Stoppuhr unter den Sekunden die Restzeit. Die Shot-Zeit beginnt erst nach der Pause. Fällt der Hebel vorher, zählt das weder als Bezug noch als Spülen. Mit 1.12 zählt die Zeit ab dem Hebel.

Ist die Hauptplatine älter als 1.12, steht ohne Rezept am großen Display bei Vorbrühen „Aus“ und bei Pause „–“, und es lässt sich nichts verstellen.

## Aufheizen und Durchwärmen

- **Restzeit:** App und großes Display sagen, wie lange es noch etwa dauert, Heizen und Durchwärmen zusammen.
- **Durchwärmen:** Sind alle Temperaturen erreicht, läuft ein Timer (0 bis 60 min, ab Werk 10), bis Brühgruppe und Tassen warm sind. War die Maschine beim Einschalten noch warm, entfällt er.
- **Einstellen:** in der App unter Einstellungen › Temperaturen und Eco oder am Display im Menü unter Aufheizen, ein Wert für beides.
- **Beide Heizungen zugleich:** ab Hauptplatine 1.12, in der App unter Einstellungen › Temperaturen und Eco. Dort wählst du, wie viel Watt höchstens zusammen. Ab Werk heizt nie beides gleichzeitig. Ändern geht nur im Standby. Steckdose und Sicherung müssen die Leistung vertragen.

## Weiter füllen?

Die Frage kommt, wenn der Dampfkessel in der Höchstfüllzeit nicht voll wird (ab Werk 30 Sekunden), zum Beispiel weil viel Wasser entnommen wurde.

1. Hahn schließen und nachsehen, ob der Wasserhahn der Maschine auf ist.
2. **Ja** füllt weiter, **Nein** schaltet in den Standby. Ohne Ja fließt kein Wasser, auch nicht nach Aus- und Einschalten.

Nur mit Ja antworten, wenn der Kessel sicher nicht voll ist. Misst die Sonde falsch, läuft er sonst über. Die Höchstfüllzeit steht in der App unter Einstellungen › Wasser und Bezug.

## Wartung und Rückspülen

Menü › Wartung zeigt drei Erinnerungen: Rückspülen (nach Bezügen), Wasserfilter und Entkalken (nach Monaten). Ab Werk ist keine eingestellt. Die Abstände stellst du in der App unter Einstellungen › Erinnerungen ein. „Erledigt“ geht in der App und am Display.

**Geführt rückspülen** am großen Display:

1. Blindsieb mit Reiniger einsetzen.
2. Fünfmal 10 Sekunden Pumpe und 10 Sekunden Pause. Du bedienst den Hebel, das Display sagt jeden Schritt an und zählt ihn herunter: „Spülen“ 10 bis 1, „Hebel runter“, „Pause“ 10 bis 1, „Hebel hoch“.
3. Sieb ausspülen und das Ganze fünfmal ohne Reiniger.

Diese Züge zählen nicht als Bezüge. Die Anleitung bricht ab, wenn du die Seite verlässt, länger als 20 Sekunden beziehst oder den Hebel 3 Minuten nicht anfasst.

## Geräte und Tastensperre

Am großen Display im Menü unter Geräte, in der App unter Einstellungen › Geräte:

- **Nachtzeit:** von und bis.
- **Großes Display:** Helligkeit am Tag, nachts und im Standby, Tastensperre.
- **Kleines Display:** ein oder aus und was es zeigt.
- **Status-LED:** aus, leuchtet oder blinkt, dazu Blinken beim Aufheizen und bei Fehlern. Ab Werk ist sie aus.

**Tastensperre** zum Putzen: Das Display zeigt nur noch die Temperaturen. Dreimal unten tippen entsperrt. Bezug, Standby und Fehler gehen vor.

## Kleines Display

Es zeigt beim Vorbrühen „Vorbrühen“ (ab Version 4), große Sekunden während des Bezugs, danach die letzte Zeit und sonst den Zustand mit Symbol und Wort. Haben die Kessel ihr Soll und läuft noch die Durchwärmzeit, steht dort „Vorwärmen“ mit Stoppuhr und Restzeit (ab Version 6). Im Standby bleibt es dunkel. „Keine Daten“ heißt: Seit 2 Sekunden kommt nichts vom ESP an, zum Beispiel während eines Updates.

## Bedienung in der App

Im selben WLAN unter rocket.local. Vier Reiter:

| Reiter | Was du dort findest |
|---|---|
| Maschine | Zustand, Temperaturen, Ein und Standby, Restzeit, letzter Shot, Zeitplan, Waage, Mühle |
| Kaffee | Rezepte und Zielmarken: Shot-Ziel, Vorbrühen, Ende des Bezugs. Mit aktivem Rezept gelten dessen Werte |
| Verlauf | „Bezüge“ mit Zeit, Gewicht und Bewertung, „Heizung“ mit beiden Kesseln, Aufheizen und Strom. Welche Hälfte zuerst kommt, änderst du durch Ziehen |
| Einstellungen | alles Übrige. Manche Werte lassen sich nur im Standby ändern |

- **Sprache:** unter Einstellungen › Region oder am großen Display unter Region. Sie gilt überall zugleich: großes Display, kleines Display (ab Version 5) und App. Einige Seiten des großen Displays, zum Beispiel Menü und Wartung, wechseln erst im nächsten Standby. Das dauert rund eine Minute, das Display zeigt solange „Software wird aktualisiert“. Schaltest du dabei ein, geht das vor, und der Rest folgt im nächsten Standby.
- **Einheiten:** unter Einstellungen › Region °C oder °F (App und großes Display) und bar oder psi (App), unabhängig von der Sprache.
- **Zeitplan** (Maschine, Schaltfläche mit dem Kalender, oder Einstellungen › Zeitplan): Pläne nach Wochentagen und „Abwesend“. Ab Werk gibt es keine. Der Kalender am großen Display gehört dazu.
- **Strom:** Verbrauch heute und der letzten Tage, mit Strompreis auch in Euro. Die Werte sind aus der Heizleistung geschätzt, die Platine misst keinen Strom.
- **Technik und Service:** Software, Einrichtung, Fehler, Diagnose, Service und Regler.

## Mühle

Der ESP schaltet die Kaffeemühle über eine smarte Steckdose im eigenen WLAN (Shelly, Meross, Tasmota oder Matter), ohne Automation in Apple Home und ohne Cloud. Ohne eingerichtete Steckdose ist davon nichts zu sehen.

- **Einrichten:** Einstellungen › Geräte › Mühle. „Steckdose suchen“ oder die Adresse selbst eintragen. Vor dem Speichern auf den Namen in der Trefferliste achten, damit nicht ein anderes Gerät geschaltet wird. Am besten der Steckdose im Router eine feste Adresse geben.
- **Meross anlernen (ohne Konto):** Taste an der Steckdose halten, bis die LED gelb und grün blinkt (etwa 5 bis 10 Sekunden). In der App „Steckdose anlernen“ antippen, den Rest macht der ESP: Er wechselt etwa eine Minute in das WLAN der Steckdose, gibt ihr einen eigenen Schlüssel und dein WLAN, kommt zurück und sucht sie. So lange ist die App nicht erreichbar, die Maschine regelt weiter, geschaltet wird nichts. Das geht nur ohne Bezug und ohne laufendes Update. Stehen mehrere Steckdosen zur Wahl, die der Mühle antippen.
- **Gut zu wissen:** Das WLAN der Steckdose ist offen. Wer in diesem Moment in der Nähe mithört, könnte dein WLAN-Passwort lesen. Eine so angelernte Steckdose ist nicht mehr in der Meross-App und nicht mehr über das Meross-Plugin der Homebridge zu sehen. In Apple Home erscheint sie als „Mühle“ über die Rocket. Zurück geht es jederzeit: mit derselben Taste zurücksetzen und in der Meross-App einrichten. Die LED kann dauernd grün blinken, weil die Steckdose den Server von Meross sucht.
- **Anlernen klappt nicht:** „Keine Steckdose gefunden“: Sie muss gelb und grün blinken. Manche Modelle zeigen ihr WLAN nicht, dann „Name des WLANs eingeben“ (Meross_SW_…). „Sieht dein WLAN nicht“: Sie braucht 2,4 GHz und guten Empfang. „Im WLAN nicht zu finden“: „Noch einmal suchen“, der Schlüssel ist gespeichert. Hilft das nicht, die Steckdose zurücksetzen und neu anlernen.
- **Schlüssel von Hand statt Anlernen:** Soll die Steckdose in der Meross-App bleiben, braucht die Rocket ihren Geräteschlüssel. Wer ihn kennt, trägt ihn über „Schlüssel von Hand eingeben“ ein. Eine Anmeldung am Meross-Konto gibt es ab ESP 0.3.9 nicht mehr, früher so eingerichtete Steckdosen laufen weiter.
- **Nicht die Steckdose der Maschine wählen:** Hängt auch die Maschine an einer smarten Steckdose, würde „Mit dem Standby“ sie samt ESP stromlos schalten.
- **Meross antwortet nicht:** Die Steckdose muss im selben WLAN sein wie der ESP. „Zugangsdaten passen nicht“: neu anlernen oder den Schlüssel neu eintragen. Der ESP versucht es dann nicht von selbst weiter, weil die Steckdose sonst eine Weile gar nicht antwortet.
- **Matter (ab ESP 0.3.8, auch Steckdosen aus Apple Home):** In Apple Home die Steckdose öffnen, unten auf das Zahnrad tippen und „Kopplungsmodus aktivieren“ wählen. Den Code, der dort erscheint, in der App unter Mühle › „Matter“ eintragen und „Koppeln“ antippen. Die Steckdose bleibt in Apple Home, die Rocket kommt als weitere Steuerung dazu und schaltet sie direkt im WLAN. Der Code wird nicht gespeichert. Gekoppelt wird nur ohne Bezug und ohne laufendes Update. „Steckdose entfernen“ meldet die Rocket bei der Steckdose wieder ab, dafür muss sie erreichbar sein.
- **Matter koppelt nicht:** „Keine passende Steckdose gefunden“: Der Kopplungsmodus ist abgelaufen oder die Steckdose hängt an einem anderen Netz. „Nimmt den Code nicht an“: Kopplungsmodus neu aktivieren, es gilt immer nur der neue Code. „Nimmt keine weitere Steuerung an“: in Apple Home bei der Steckdose eine nicht mehr gebrauchte Steuerung entfernen. Geprüft ist der Weg für Steckdosen im WLAN, für solche über Thread nicht.
- **Shelly und Tasmota** brauchen Benutzer und Passwort nur, falls in der Steckdose gesetzt. Nach einer neuen Adresse neu eintragen.
- **In Apple Home (ab ESP 0.4.0):** Ist die Rocket dort gekoppelt, kommt eine eingerichtete Steckdose von Meross, Shelly oder Tasmota von selbst als „Mühle“ dazu, ohne neue Kopplung. Sie zeigt, was die Steckdose bestätigt hat. Antwortet die Steckdose nicht, steht dort „Keine Antwort“. Mit „Steckdose entfernen“ verschwindet auch „Mühle“. Eine über Matter gekoppelte Steckdose schaltest du in Apple Home weiter dort, wo sie schon steht, sie kommt nicht doppelt.
- **Schalten:** auf der Startseite, auf der Seite Mühle und am großen Display. Ein Schalten von Hand gilt, bis die Automatik das nächste Mal schaltet.
- **Einschalten:** „Von Hand“, „Mit der Maschine“ (auch beim Zurückkommen aus dem Standby), „Wenn durchgewärmt“ oder „Nur zum Mahlen“.
- **Nur zum Mahlen:** „Start“ am großen Display führt durch den Kaffee. Beim Schritt „Mahlen“ geht die Mühle an. Nach dem Wiegen läuft sie noch so lange weiter, wie bei „Nachlaufen“ steht (0 bis 300 s, ab Werk 60), falls etwas fehlt. Bei 0 geht sie beim Abnehmen sofort aus. Mit dem Hebel geht sie sofort aus. Von Hand eingeschaltet, geht sie mit dem nächsten Bezug aus.
- **Ausschalten:** „Mit dem Standby“, egal wie die Mühle eingeschaltet wurde.
- **Antwortet nicht:** Steckdose ohne Strom, andere Adresse oder falsche Zugangsdaten. Die Mühle bleibt dann, wie sie ist. Wird die Maschine am Netzschalter getrennt, kann die Mühle an bleiben.

## WLAN

- **Erstes Einrichten:** Die Maschine öffnet das WLAN „Rocket-R58-“ mit vier Zeichen dahinter. Verbinden und 192.168.4.1 öffnen. Solange sie noch nie in einem WLAN war und nichts gekoppelt ist, ist dieses Netz offen, und dein WLAN-Passwort geht unverschlüsselt darüber. Danach hat es ein Passwort. Das große Display zeigt Name, Passwort und QR-Code.
- **WLAN ändern:** am großen Display im Menü über ⓘ › „WLAN ändern“. Das eigene WLAN ist dann 15 Minuten lang an.
- Ein neues Netz gilt erst, wenn die Verbindung steht. Sonst bleibt das alte.

## Apple Home und andere

**Koppeln:**

1. In der App Einstellungen › Verbindungen › Apple Home öffnen und „Kopplung starten“ wählen, sie bleibt 15 Minuten offen. Den Code zeigt auch das große Display über ⓘ › „Apple Home“.
2. In der Home-App das Gerät hinzufügen und die Warnung „Nicht zertifiziertes Gerät“ bestätigen.
3. Fragt Home nach dem Namen der Bridge, „Rocket R58“ eintippen. Alle anderen Namen kommen von selbst: Rocket, Kaffeekessel, Dampfkessel, Bereit.

**Neu koppeln**, einmalig nach dem Update auf ESP 0.3.2:

1. In der Home-App die Maschine entfernen.
2. In der App unter Apple Home „Verbindungen zurücksetzen“. Fehlt der Knopf, ist schon alles getrennt.
3. Wie oben koppeln, dann Räume und Automationen neu zuweisen.

**Home Assistant und MQTT:** Einstellungen › Verbindungen › MQTT, ab Werk aus. Für Homebridge gibt es ein eigenes Plugin im Projektordner. Zusammen mit Apple Home erscheinen Geräte doppelt, dann nur einen Weg nutzen.

## Kennwort

Ab Werk gibt es keines. **Ohne Kennwort kann jedes Gerät im Heimnetz alles, auch Software aufspielen.** Setzen unter Einstellungen › Verbindungen › Kennwort, mindestens 6 Zeichen.

- **Geschützt** sind dann Einstellungen, Automatiken, WLAN, Apple Home, MQTT und Updates.
- **Frei bleiben** Ansehen und Bedienen, auch das Einschalten.
- **Vergessen:** Maschine von Hand in Standby schalten, dann den Hebel dreimal innerhalb von 10 Sekunden anheben.
- Die Verbindung ist unverschlüsselt. Nimm ein Kennwort, das du sonst nirgends benutzt, und gib die Maschine nie ins Internet frei.

## Was ohne ESP oder Display geht

| | ohne ESP | ohne Display |
|---|---|---|
| Heizen, Beziehen, Füllen | ja | ja |
| Alle Schutzabschaltungen | ja | ja |
| Ein, Standby, Temperaturen | am Display | in der App |
| Fehler sehen und quittieren | am Display | in der App |
| ECO und Uhr | ja | ja |
| Kalender, Vorbrühen einstellen, Wartung, kleines Display, Mühle | nein | in der App |
| Apple Home, Verlauf, Diagnose | nein | ja |
| Einrichtung und Update | nein | ja |

## Update

Spätere Versionen kommen über die App, ohne Ausbau und ohne CNP. Vorher die Maschine in Standby schalten, Hebel unten. Reihenfolge, wenn mehreres ansteht:

1. **Hauptplatine:** Einstellungen › Technik und Service › Software der Hauptplatine. Warten, bis die neue Version läuft. So lange sind Heizungen, Pumpe und Ventile aus.
2. **ESP:** Einstellungen › Technik und Service › Entwickler › Admin › Update. Danach mindestens 90 Sekunden eingeschaltet lassen, sonst kehrt er zur alten Software zurück.
3. **Großes Display:** mit dem Werkzeug im Projektordner vom Rechner aus, siehe Anleitung „Updates“.
4. **Kleines Display:** Einstellungen › Geräte › Kleines Display › Software.

- Bricht das Update der Hauptplatine ab, bleibt die Maschine aus und wartet. Einfach neu starten, auch nach Aus- und Einschalten.
- Meldet sich die Hauptplatine gar nicht mehr, heißt der Knopf „Neu aufspielen“. Die Seite sagt dann, wann du die Maschine aus- und wieder einschaltest, danach geht es von selbst weiter.
- Nach jedem Einschalten wartet die Hauptplatine rund 5 Sekunden, ob ein Update kommt. Erst dann startet das Programm, so lange bleiben alle Ausgänge aus.
- Die Einstellungen bleiben erhalten.

## Fehler

Ein Tipp auf die Nummer öffnet in der App Ursachen, Prüfschritte und Livewerte. Vor jedem Griff an Stecker: Netzstecker ziehen und abkühlen lassen.

| Nr. | Fehler | Zuerst tun |
|---|---|---|
| F01 | Temperaturfühler Kaffee defekt | Stecker CN2 prüfen |
| F02 | Temperaturfühler Dampf defekt | Stecker CN1 prüfen |
| F03 | Temperaturfühler 3 defekt | kommt hier nicht vor |
| F04 | Kaffeekessel zu heiß | Steigt er weiter: sofort Netzstecker ziehen |
| F05 | Dampfkessel zu heiß | Steigt er weiter: sofort Netzstecker ziehen |
| F06 | Kaffeekessel wird nicht warm | Der Kessel kann trotzdem heiß sein. 30 Minuten am Strom lassen, erst dann lässt sich der Fehler quittieren. Danach Netzstecker ziehen, Fühler am Kessel und Stecker CN8 prüfen |
| F07 | Dampfkessel wird nicht warm | Der Kessel kann trotzdem heiß sein. 30 Minuten am Strom lassen, erst dann lässt sich der Fehler quittieren. Danach Netzstecker ziehen, Fühler am Kessel und Stecker CN7 prüfen |
| F08 | Kaffeekessel heizt zu schnell | Wasserhahn auf? Kessel ist vielleicht leer |
| F09 | Dampfkessel heizt zu schnell | Kesselsonde prüfen, Kessel ist vielleicht leer |
| F10 | Kaffeeheizung schaltet nicht ab | **Sofort Netzstecker ziehen** |
| F11 | Dampfheizung schaltet nicht ab | **Sofort Netzstecker ziehen** |
| F12 | Kessel füllt nicht | Wasserhahn aufdrehen. „Weiter füllen?“ nur mit Ja beantworten, wenn der Kessel sicher nicht voll ist |
| F13 | Wasserstand im Kessel unklar | Kesselsonde und Stecker CN3 prüfen |
| F14 | Wasser unter der Maschine | Nur mit eingeschaltetem Lecksensor (ab Software 1.21): Wasserhahn zudrehen, Netzstecker ziehen, Leck suchen |
| F15 | Sicherheitsabschaltung gestört | kommt hier nicht vor |
| F16 | Steuerung zu heiß | kommt hier nicht vor |
| F17 | Strommessung stimmt nicht | kommt hier nicht vor |
| F18 | Sicherung für Sensoren oder Licht ausgelöst | kommt hier nicht vor |
| F19 | Zu wenig Wasser im Tank | Tank füllen. Am Festwasser die Wasserquelle auf Festwasser stellen |
| F20 | Steuerung hat neu gestartet | Quittieren, Grund in der Diagnose ansehen |
| F21 | Einrichtung nicht abgeschlossen | Einrichtung in der App abschließen |
| F22 | Einstellungen zurückgesetzt | Quittieren, Einrichtung neu machen |
| F23 | Maschine braucht zu viel Strom | kommt hier nicht vor |
| F24 | Selbsttest fehlgeschlagen | kommt hier nicht vor |
| F25 | Pumpe macht eine Pause | Hebel nach unten legen und warten |
| F26 | Maschine schaltet nicht ein (Sicherung F3) | kommt hier nicht vor |
| F27 | Relais klebt, Strom bleibt an | kommt hier nicht vor |

F19, F21 und F25 verschwinden von selbst. Alle anderen müssen quittiert werden. Danach steht die Maschine im Standby.

## Diagnose

Die Diagnose zeigt, was die Platine gerade misst und schaltet:

- **Fühler:** Temperatur und Rohwert beider Kessel.
- **Wasser und Hebel:** Kesselsonde, Tanksonde oder Lecksensor, Hebel.
- **Ausgänge:** was gerade eingeschaltet ist.
- **Verbindung:** ob Platine und Display antworten.
- **Neustarts:** Anzahl und Grund.
- **Takt:** wie genau die Uhr im Chip geht, mit Vorschlag zur Korrektur.
- **Speicher des ESP:** freier Speicher, kleinster Wert seit dem Start und nach dem Koppeln einer Matter-Steckdose die Werte davon.

## Service

Einzelne Ausgänge zur Fehlersuche schalten. Nur aus dem Standby.

- Taste halten schaltet ein, Loslassen schaltet ab.
- Die Hauptplatine schaltet auch selbst ab: Pumpe und Ventile nach 5 Sekunden, Heizungen nach 2 Sekunden ohne neuen Befehl.
- Eine Heizung läuft höchstens 10 Sekunden, dann sind 50 Sekunden Pause.
- Heizungen gehen nur mit nasser Kesselsonde und unter 90 °C.
- Alle Schutzabschaltungen bleiben aktiv.
