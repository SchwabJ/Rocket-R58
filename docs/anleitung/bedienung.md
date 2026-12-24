# Bedienung

Diese Seite beschreibt die Maschine mit eigener Software auf Hauptplatine und ESP. Funktionen, die erst mit einer bestimmten Version kommen, sind mit „ab Version …“ gekennzeichnet. Viele Funktionen sind am Rechner getestet, aber an der Maschine noch wenig erprobt.

> **Sicherheit zuerst**
>
> - **Setze ein Kennwort.** Ohne gesetztes Kennwort kann jedes Gerät in deinem Heimnetz die Maschine bedienen und auch eigene Software aufspielen. Du setzt es in der App unter **Einstellungen › Verbindungen › Kennwort**. Was es schützt, steht unter [Kennwort](#kennwort).
> - **Gib die Maschine nie ins Internet frei.** Keine Portfreigabe im Router, keine Weiterleitung von außen. Die Verbindung ist unverschlüsselt (HTTP).
> - In der Maschine liegen **230 V** und Druckkessel. Vor jedem Öffnen den Netzstecker ziehen und abkühlen lassen.

## An der Maschine

- **Ein und Standby:** am großen Display. Stromlos ist die Maschine erst mit gezogenem Netzstecker.
- **Bezug:** Hebel hoch startet, Hebel runter stoppt. Stand der Hebel beim Einschalten schon oben, erst nach unten legen.
- **Temperaturen:** im Menü. Ab Hauptplatine 1.7 Kaffee 40 bis 98 °C (ab 1.12 bis 100 °C), Dampf 40 bis 126 °C. Dort lässt sich der Dampfkessel abschalten.
- **ECO:** ab Werk aus, im Menü einschaltbar. Dann geht die Maschine 90 Minuten nach dem letzten Bezug in Standby. Hebel hoch und wieder runter schaltet sie wieder ein, nur aus diesem Standby.
- **Auto-Standby:** ab Werk nach 120 Minuten.
- **„Weiter füllen?“:** kommt, wenn der Kessel in der Höchstfüllzeit nicht voll wird, auch wenn viel Wasser entnommen wurde. Ab Hauptplatine 1.12 gilt die eingestellte Höchstfüllzeit auch beim Nachfüllen, und „Ja“ und „Nein“ am Display wirken immer. Erst den Hahn schließen, dann Ja. Nur mit Ja antworten, wenn der Kessel sicher nicht voll ist. Bei falsch messender Sonde läuft er sonst über.
- **Uhr:** läuft mit der Knopfzelle weiter. Mit WLAN stellt sie sich selbst.
- **Fehler:** Name und Hinweis auf dem Display. „OK“ quittiert, sobald die Ursache weg ist. Bei „schaltet nicht ab“ sofort den Netzstecker ziehen.
- Ein Entkalkprogramm gibt es auf der Originalplatine nicht. Vorbrühen gibt es ab Hauptplatine 1.12: in der App im Tab „Kaffee“ › „Vorbrühen“ einschalten und dort „Pumpe an“ und „Pause“ wählen. Die Maschine spült auch nicht von selbst. Das [Rückspülen](#wartung-und-rückspülen) führt dich das Display an.

## Großes Display

Der Aufbau folgt dem Original. Die Nummern sind die Seitennummern im Display.

| Seite | Inhalt | Braucht den ESP |
|---|---|---|
| 1 bis 7, 11 bis 17 | Start, Standby, Hauptseite, Bezug, Menü, Einstellungen wie beim Original | nein |
| 8 bis 10, 18 bis 21, 24 | Kalender | ja |
| 25, 27, 28 | WLAN und App, QR-Code zum eigenen WLAN der Maschine | ja |
| 26 | Zustand: Versionen, letzter Fehler | ja |
| 29, 30 | Aufheizen und Mühle (30 ohne Mühle) | ja |
| 31 bis 34 | „Anzeigen“: Nachtzeit, großes und kleines Display, Status-LED (ab Hauptplatine 1.9 und ESP 0.2.0) | ja |
| 35, 36 | „Wartung“ und „Rückspülen“ (ab ESP 0.3.0 mit neuem Displaysatz) | ja |
| 37 | „Weitere Einstellungen“ mit QR-Code zur App (ebenso) | ja |
| 38 | Tastensperre zum Putzen (ebenso) | ja |
| 39 | „Nur mit WLAN-Modul“ | |
| 54 | Kessel füllt nicht, „Weiter füllen?“ | nein |
| 60 und 81 | Einrichtung noch offen | nein |
| 60 + Fehlernummer | Fehlerseiten | nein |
| 88 | Software wird aktualisiert | |

**Menü:** Heizkessel, Aufheizen, Shot-Ziel, Vorbrühen, ECO, Kalender, Datum und Uhrzeit, Wassereinlauf, Anzeigen, Wartung. Über das ⓘ im Menü kommst du zu „Weitere Einstellungen“.

**Vorbrühen** (ab Hauptplatine 1.12): einschalten und mit − und + einstellen, wie lange die Pumpe anläuft (0,5 bis 8 s) und wie lange die Pause danach dauert (0,5 bis 10 s). Bei älterer Hauptplatine steht „–“ statt der Zahlen.

Mit einer Hauptplatine ab 1.12 beginnt die Shot-Zeit erst nach der Pause: Bis dahin bleiben die Sekunden des großen Displays auf 0, darunter zählt eine Stoppuhr die Restzeit, die App zeigt „Vorbrühen“ und das kleine Display ab Version 4 auch. Mit 1.12 zählt die Zeit ab dem Hebel.

**Anzeigen:** Nachtzeit (von, bis), Helligkeit des großen Displays am Tag, nachts und im Standby, Sprache, Tastensperre, kleines Display ein oder aus und was es zeigt, Status-LED (aus, leuchtet, blinkt, Blinken beim Aufheizen und bei Fehlern). Die Status-LED ist ab Werk aus. Die Helligkeit stellt die Hauptplatine ab Version 1.9 ein.

**Tastensperre:** unter Anzeigen › Großes Display. Zum Putzen zeigt das Display nur noch die Temperaturen. Dreimal unten tippen entsperrt. Bezug, Standby und Fehler gehen vor, danach sperrt es wieder. Ein Neustart des ESP hebt die Sperre auf, ausgesperrt ist niemand.

**Weitere Einstellungen:** QR-Code zur App, „Apple Home“ mit dem Kopplungscode, „WLAN ändern“ und „Zustand“. Zeigt das Display keinen QR-Code, öffne `rocket.local`.

Sprachen: Deutsch, Englisch, Italienisch, Französisch, Schwedisch. Einige neue Seiten (Wartung, Weitere Einstellungen, Tastensperre) gibt es vorerst nur auf Deutsch.

![Seiten des großen Displays](../readme/2026/display_kontaktbogen_1.png)

## Wartung und Rückspülen

Menü › Wartung zeigt drei Erinnerungen: **Rückspülen** (nach Bezügen), **Wasserfilter** und **Entkalken** (nach Monaten). Ab Werk ist keine eingestellt. Die Abstände stellst du in der App unter **Einstellungen › Erinnerungen** ein, dort kannst du auch jederzeit „Erledigt“ tippen. Am Display fragt „Erledigt“ noch einmal mit „Sicher?“.

**Geführt rückspülen:** Blindsieb mit Reiniger einsetzen und den Hebel bedienen, das Display zählt mit. Erst 5 × (10 s Pumpe, 10 s Pause) mit Reiniger, dann das Sieb ausspülen, dann 5 × klar. Ein Countdown läuft mit. Diese Züge zählen nicht in Statistik und Wartungszähler. Die Anleitung endet nach dem letzten Zug. Sie bricht auch ab, wenn du die Seite verlässt, länger als 20 s beziehst oder 3 Minuten lang den Hebel nicht anfasst.

## Kleines Display (Shot-Timer)

Zeigt eine Tasse beim Einschalten, beim Vorbrühen „Vorbrühen“ (ab Version 4; Version 3 zeigt dabei „Keine Daten“), große Sekunden während des Bezugs, danach die letzte Zeit (ab Werk 20 s) und Zustand mit Symbol und Wort. Im Standby und ECO bleibt es dunkel. Kommt 2 Sekunden lang nichts an, zeigt es „Keine Daten“. Es braucht den ESP.

![Ansichten des Shot-Timers](../shot_timer/anzeigen.png)

Das Bild zeigt alle Zustände, die die Software des Displays kennt. „Spült“ und „Entkalkt“ kommen auf der Originalplatine nicht vor.

## App (Weboberfläche)

Im selben WLAN unter `http://rocket.local`. Vier Reiter. Beim Wechseln lädt die App nicht neu, jeder Reiter behält Stand und Bildlauf.

| Reiter | Inhalt |
|---|---|
| Maschine | Zustand, Temperaturen, Ein und Standby, Aufheizzeit, letzter Shot, Zeitplan, Mühle |
| Kaffee | Rezepte, Logbuch, Zielfenster |
| Verlauf | Temperaturen und Werte über die Zeit, dazu „Strom“ |
| Einstellungen | Aussehen, Region, Temperaturen und Eco, Wasser und Bezug, An der Maschine, Erinnerungen, Verbindungen, Technik und Service, Sichern und Handbuch |

**Einheiten:** Unter **Einstellungen › Region** wählst du °C oder °F (App und großes Display) und bar oder psi (App), unabhängig von der Sprache.

**Zustand:** Senkst du einen Sollwert, steht dort „Kühlt ab“ statt „Heizt auf“.

**Eingriffe der Hauptplatine** (ab ESP 0.3.0): Setzt sie eine Heizung kurz aus, um einen Fühler zu prüfen, oder sperrt sie die Pumpe, steht das als ruhiger Hinweis auf der Seite Maschine und im Journal (**Einstellungen › Technik und Service › Entwickler › Werte und Journal**). Ein Fehler ist das nicht.

**Strom** (Reiter Verlauf, ab ESP 0.3.0): Verbrauch heute und der letzten Tage, aufgeteilt in Aufheizen, Warmhalten und Bezüge, mit Strompreis auch in Euro. Die Hauptplatine misst keinen Strom. Die Werte sind **geschätzt** aus der Heizleistung, der Pumpe und dem Ruheverbrauch, du kannst sie anpassen.

<img src="../readme/2026/app_strom.png" width="260" alt="App: Verlauf, Seite Strom">

**Beide Heizungen zugleich** (ab Hauptplatine 1.12): unter **Einstellungen › Temperaturen und Eco** erlaubst du es und wählst, wie viel Watt höchstens zusammen. Höchstens sind es beide Heizungen voll, bei 2 × 1.400 W also 2.800 W. Ab Werk heizt nie beides gleichzeitig. Ändern geht nur im Standby. Prüfe vorher, was Steckdose und Sicherung deines Stromkreises vertragen.

Unter **Technik und Service**: Software der Hauptplatine, Einrichtung, Fehler mit Ursachen und Prüfschritten, Diagnose, Service (Ausgänge einzeln schalten, nur im Standby), Regler. Ab Hauptplatine 1.12 schwingt der Regler nach einem Bezug kaum noch über.

Unter **Zeitplan** (auf der Seite Maschine): Pläne nach Wochentagen und „Abwesend“. Ab Werk gibt es keine Pläne. Der Kalender am großen Display und der Zeitplan gehören zusammen.

Bis zu 32 Rezepte, 500 Einträge im Logbuch. Verlauf, Bezüge und Tageswerte überstehen Neustarts.

## Durchwärmen und Aufheizen

App und großes Display sagen, wie lange es etwa noch dauert. Sind alle Temperaturen erreicht, läuft das Durchwärmen (0 bis 60 Minuten, ab Werk 10), bis Brühgruppe und Tassen warm sind. War die Maschine noch warm, entfällt es.

## Mühle

Wahlweise über eine smarte Steckdose im eigenen WLAN (Shelly, auch mit shelly-homekit, Meross, Tasmota), ohne Cloud. Einrichten unter **Einstellungen › An der Maschine › Mühle**. Regeln: Einschalten von Hand, mit der Maschine oder wenn durchgewärmt; Ausschalten mit dem Standby. Meross braucht den Geräteschlüssel des eigenen Kontos. Am besten der Steckdose im Router eine feste Adresse geben. An echten Steckdosen noch nicht geprüft.

## WLAN

**Erstes Einrichten:** Die Maschine öffnet ein eigenes WLAN „Rocket-R58-XXXX“. Verbinde dich und öffne die angezeigte Seite. Solange die Maschine noch nie in einem WLAN war und nichts gekoppelt ist, ist dieses Netz offen.

**Danach** ist das eigene WLAN nur noch mit Passwort da. Name, Passwort und QR-Code zeigt das große Display.

- **WLAN ändern:** am Display unter ⓘ › „WLAN ändern“. Das eigene WLAN ist dann 15 Minuten lang eingeschaltet, mit Passwort.
- Ohne Kopplung mit Apple Home öffnet es sich auch von selbst, wenn das Heimnetz 60 s fehlt. Ist die Maschine gekoppelt, öffnet es sich nur auf deinen Wunsch.
- Ein neues Netz übernimmt die Maschine erst, wenn die Verbindung wirklich steht. Sonst bleibt das alte.

## Apple Home und Matter

Der ESP ist eine Matter-Bridge. Apple Home zeigt beim Koppeln jeden Eintrag mit Namen: „Rocket“ (Ein und Standby, „Hey Siri, Rocket einschalten“), „Kaffeekessel“, „Dampfkessel“, „Bereit“, „Wartung fällig“, „Gefahr Heizung“ (Netzstecker ziehen).

1. Die Maschine ins WLAN bringen (siehe oben).
2. Den Code holen: am großen Display unter ⓘ › „Apple Home“ oder in der App unter **Einstellungen › Verbindungen › Apple Home**. Dort öffnet „Kopplung starten“ die Kopplung für 15 Minuten.
3. In der Home-App das Gerät hinzufügen. Die Warnung „Nicht zertifiziertes Gerät“ bestätigen (Test-Kennungen, Eigenbau). Fragt Home nach dem Namen der Bridge selbst, „Rocket R58“ eintippen: Diesen einen Namen übernimmt Apple nicht.

**Nach dem Update neu koppeln** (einmalig; Apple liest die Namen nur beim Koppeln):
1. In der Home-App die Maschine entfernen.
2. In der App unter **Apple Home** „Verbindungen zurücksetzen“. Die Maschine startet neu, WLAN und Einstellungen bleiben. Fehlt der Knopf, ist schon alles getrennt: dann weiter mit Schritt 3.
3. Wie oben neu koppeln. Räume und Automationen in der Home-App danach neu zuweisen.

## Homebridge

Das Plugin in [integration/homebridge-rocket-r58](../../integration/homebridge-rocket-r58/) bringt Schalter, Thermostate, „Bereit“, Störung, Gefahr, Wartung und Mühle in Apple Home. Es spricht direkt mit dem ESP. Zusammen mit Matter erscheinen Geräte doppelt, dann nur einen Weg nutzen.

## Home Assistant und MQTT

Unter **Einstellungen › Verbindungen › MQTT**, ab Werk aus (ab ESP 0.2.0). Mit automatischer Erkennung für Home Assistant. Mit einem echten Server noch nicht geprüft.

## Kennwort

Ab Werk gibt es keines (ab ESP 0.2.0). **Ohne Kennwort kann jedes Gerät im Heimnetz alles, auch Software aufspielen.** Setze deshalb eines: **Einstellungen › Verbindungen › Kennwort**, mindestens 6 Zeichen.

- **Geschützt** sind dann Einstellungen, Automatiken, WLAN, Apple Home, MQTT und Updates. Dafür musst du dich an jedem Gerät einmal anmelden.
- **Frei bleiben** Ansehen und Bedienen, zum Beispiel Ein, Standby, Sollwerte, Rezepte und Logbuch. Das Kennwort hält also niemanden im Heimnetz davon ab, die Maschine einzuschalten.
- Ein neues Kennwort meldet alle anderen Geräte ab.
- Die Verbindung ist unverschlüsselt (HTTP). Nimm ein Kennwort, das du sonst nirgends benutzt.
- **Vergessen:** Maschine von Hand in Standby schalten, dann den Hebel dreimal innerhalb von 10 Sekunden anheben.

## Ohne ESP oder ohne Display

| | ohne ESP | ohne Display |
|---|---|---|
| Heizen, Beziehen, Füllen, Schutzabschaltungen | ja | ja |
| Ein, Standby, Temperaturen | am Display | in der App |
| Fehler sehen und quittieren | am Display | in der App |
| Kalender, Apple Home, Verlauf, Diagnose | nein | ja |
| Einrichtung und Update | nein | ja |
