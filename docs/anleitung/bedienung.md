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
- **ECO:** ab Werk aus, im Menü einschaltbar. Dann geht die Maschine 90 Minuten nach dem letzten Bezug oder der letzten Bedienung in Standby. Hebel hoch und wieder runter schaltet sie wieder ein, nur aus diesem Standby.
- **Nach dem letzten Kaffee:** Mit ESP hält die Maschine die Kessel zuerst kühler („Absenken nach“, ab Werk aus) und geht später in Standby („Standby nach“, ab Werk 120 Minuten). Solange die Kessel kühler sind, stehen am großen Display zwei Tasten nebeneinander: links Ein/Aus für den direkten Weg in den Standby, rechts **Aufwärmen**. „Aufwärmen“ am Display, in der App oder der Hebel holen die volle Temperatur zurück; warte mit dem Kaffee, bis sie erreicht ist. Einstellen in der App unter Einstellungen › Temperaturen und Eco.
- **„Weiter füllen?“:** kommt, wenn der Kessel in der Höchstfüllzeit nicht voll wird, auch wenn viel Wasser entnommen wurde. Ab Hauptplatine 1.12 gilt die eingestellte Höchstfüllzeit auch beim Nachfüllen, und „Ja“ und „Nein“ am Display wirken immer. Erst den Hahn schließen, dann Ja. Nur mit Ja antworten, wenn der Kessel sicher nicht voll ist. Bei falsch messender Sonde läuft er sonst über.
- **Uhr:** läuft am Display mit der Knopfzelle weiter. Mit Internet stellt sie sich selbst, sonst [von Hand](#großes-display) (ab ESP 0.3.5).
- **Fehler:** Name und Hinweis auf dem Display. „OK“ quittiert, sobald die Ursache weg ist. Bei „schaltet nicht ab“ sofort den Netzstecker ziehen.
- Ein Entkalkprogramm gibt es auf der Originalplatine nicht. Vorbrühen gibt es ab Hauptplatine 1.12: Du stellst es im Rezept ein, am großen Display unter Menü › Shots oder in der App. Ohne aktives Rezept geht es am Display über „Ohne Rezept“ › „Bearbeiten“ oder in der App im Tab „Kaffee“ › „Vorbrühen“. Die Maschine spült auch nicht von selbst. Das [Rückspülen](#wartung-und-rückspülen) führt dich das Display an.

## Großes Display

Der Aufbau folgt dem Original. Die Nummern sind die Seitennummern im Display.

| Seite | Inhalt | Braucht den ESP |
|---|---|---|
| 1 bis 7, 11 bis 17 | Start, Standby, Hauptseite, Bezug, Menü, Einstellungen wie beim Original | nein |
| 8 bis 10, 18 bis 21, 24 | Kalender | ja |
| 25, 27, 28 | WLAN und App, QR-Code zum eigenen WLAN der Maschine | ja |
| 26, 31, 33 | „Shots“: Rezepte und Verlauf, ein Rezept, ein Shot (ab ESP 0.3.3) | ja |
| 29, 30 | Mühle, Aufheizen (ab ESP 0.4.7 zwei eigene Seiten) | ja |
| 32, 34, 51, 52, 55 | „Geräte“: großes und kleines Display, Status-LED, Waage, Mühle, Nachtzeit; „Region“ (ab Hauptplatine 1.9 und ESP 0.2.0) | ja |
| 35, 36 | „Wartung“ und „Rückspülen“ (ab ESP 0.3.0, Schritt für Schritt ab 0.4.0, je mit passendem Displaysatz) | ja |
| 37 | „Weitere Einstellungen“ mit QR-Code zur App (ebenso) | ja |
| 38 | Tastensperre zum Putzen (ebenso) | ja |
| 39 | „Nur mit WLAN-Modul“ | |
| 53 | Zustand: Versionen, letzter Fehler | ja |
| 54 | Kessel füllt nicht, „Weiter füllen?“ | nein |
| 57 | Uhrzeit: Internet oder Manuell (ab ESP 0.3.5 mit neuem Displaysatz) | ja |
| 60 und 81 | Einrichtung noch offen | nein |
| 60 + Fehlernummer | Fehlerseiten | nein |
| 88 | Software wird aktualisiert | |

**Zurück** geht es auf jeder Menü- und Einstellungsseite über den Pfeil oben links. Die Leiste unten gibt es nur auf der Hauptseite; „Soll“ öffnet die Seite Heizkessel (ab ESP 0.3.7, davor hatte sie eine eigene Leiste).

**Menü** (ab ESP 0.4.9 mit neuem Displaysatz): Heizkessel, Aufheizen, Shots, ECO, Kalender, Wassereinlauf, Geräte, Region, Wartung. Sprache, Einheiten und Uhrzeit stehen unter Region. Über das ⓘ im Menü kommst du zu „Weitere Einstellungen“.

**Shots** (ab ESP 0.3.3 mit neuem Displaysatz): vierte Taste unten auf der Hauptseite, im Menü die Zeile „Shots“. Oben wechselst du zwischen „Rezepte“ und „Verlauf“.

- **Rezept antippen:** „Verwenden“ stellt Temperatur, Vorbrühen und Shot-Ziel in einem ein, „Als Standard“ macht es zum Standardrezept, „Bearbeiten“ (ab ESP 0.4.5) öffnet alle Werte mit − und +, dazu unter „Ende“, ob der Bezug von Hand, nach Gewicht oder nach Zeit endet. Ab ESP 0.3.7 steht auf der Taste selbst, was gilt: „✓ Aktiv“, „✓ Standard“. Läuft gerade ein Bezug, steht dort „Nach dem Bezug“, und es gilt danach.
- **Shot antippen:** mit Sternen bewerten oder „Als Rezept speichern“. Nach einem neuen Shot öffnet die Taste zehn Minuten lang gleich den Verlauf. Er zeigt die 10 neuesten Shots, in der App stehen alle.
- **Neues Rezept** (ab ESP 0.4.9 mit neuem Displaysatz): Taste unten im Reiter Rezepte. Sie legt ein Rezept mit den gerade geltenden Werten an („Rezept 1“, „Rezept 2“ …) und öffnet es, dann „Bearbeiten“. Aktiv wird es erst mit „Verwenden“. Bei 20 Rezepten steht dort „Speicher voll“.
- **Rezept löschen** (ab ESP 0.4.10 mit neuem Displaysatz): Rezept antippen, dann „Löschen“ neben „Bearbeiten“. Auf der Taste steht 5 s lang „Wirklich?“, erst ein zweiter Tipp löscht, schnelles Doppeltippen nicht. Die Bezüge bleiben im Verlauf. War das Rezept aktiv, bleiben Temperatur und Vorbrühen, wie sie sind. Shot-Ziel, Menge und Ende des Bezugs kommen dann aus „Ohne Rezept“, bis du ein anderes Rezept verwendest.
- Die Taste „Shots“ schaltest du unter Geräte › Großes Display ab. Namen änderst du in der App.

![Seiten „Shots“: Rezepte, ein Rezept, Verlauf, ein Shot](../readme/2026/display_shots.png)

**Vorbrühen** (ab Hauptplatine 1.12): Du stellst es im Rezept ein, unter Shots › Rezept antippen › „Bearbeiten“. Mit − und + wählst du, wie lange die Pumpe anläuft (0,5 bis 8 s) und wie lange die Pause danach dauert (0,5 bis 10 s). Unter 0,5 s Pumpe ist es aus. Ist kein Rezept aktiv, tippst du „Ohne Rezept“ › „Bearbeiten“, das gilt direkt an der Maschine. Bei älterer Hauptplatine steht dort „Aus“ und „–“, und es lässt sich nichts verstellen.

Mit einer Hauptplatine ab 1.12 beginnt die Shot-Zeit erst nach der Pause: Bis dahin bleiben die Sekunden des großen Displays auf 0, darunter zählt eine Stoppuhr die Restzeit, die App zeigt „Vorbrühen“ und das kleine Display ab Version 4 auch. Mit einer älteren Hauptplatine zählt die Zeit ab dem Hebel.

**Geräte:** Waage und Mühle ein und aus (ein Tipp auf „Mühle“ öffnet ihre Regeln), Nachtzeit (von, bis), Helligkeit des großen Displays am Tag, nachts und im Standby, Tastensperre, Taste „Shots“, Mahlempfehlung (bei der Mühle), kleines Display ein oder aus und was es zeigt, Status-LED (aus, leuchtet, blinkt, Blinken beim Aufheizen und bei Fehlern). Die Status-LED ist ab Werk aus. Die Helligkeit stellt die Hauptplatine ab Version 1.9 ein.

**Uhrzeit** (ab ESP 0.3.5 mit neuem Displaysatz): unter Region. **Internet** stellt die Uhr selbst, passend zur Zeitzone. Bei **Manuell** stellst du Stunde, Minute, Tag, Monat und Jahr mit − und +, drei Sekunden nach dem letzten Tippen gilt die neue Zeit. Nach einem Stromausfall zeigt das Display die Zeit dank Knopfzelle weiter, für App und Zeitplan muss eine von Hand gestellte Uhr neu gestellt werden.

![Geräte, Großes Display, Region, Uhrzeit, Kleines Display](../readme/2026/display_kontaktbogen_2.png)

**Tastensperre:** unter Geräte › Großes Display. Zum Putzen zeigt das Display nur noch die Temperaturen. Dreimal unten tippen entsperrt. Bezug, Standby und Fehler gehen vor, danach sperrt es wieder. Ein Neustart des ESP hebt die Sperre auf, ausgesperrt ist niemand.

**Weitere Einstellungen:** QR-Code zur App, „Apple Home“ mit dem Kopplungscode, „WLAN ändern“ und „Zustand“. Zeigt das Display keinen QR-Code, öffne `rocket.local`.

Sprachen: Deutsch, Englisch, Italienisch, Französisch, Schwedisch, umzustellen unter Region oder in der App. Die Sprache gilt überall zugleich: großes Display, kleines Display (ab Version 5) und App. Einige Seiten (Menü, Wartung, Weitere Einstellungen, Tastensperre und andere) wechseln erst im nächsten Standby, das dauert rund eine Minute.

![Hauptseite, Shot im Ziel, Bezug mit Waage, Menü, Kalender](../readme/2026/display_kontaktbogen_1.png)

![Temperaturen, Rezept bearbeiten, Ende des Bezugs, Vorbrühen, Standby](../readme/2026/display_kontaktbogen_3.png)

## Wartung und Rückspülen

Menü › Wartung zeigt drei Erinnerungen: **Rückspülen** (nach Bezügen), **Wasserfilter** und **Entkalken** (nach Monaten). Ab Werk ist keine eingestellt. Die Abstände stellst du in der App unter **Einstellungen › Erinnerungen** ein, dort kannst du auch jederzeit „Erledigt“ tippen. Am Display fragt „Erledigt“ noch einmal mit „Sicher?“.

![Wartung, Rückspülen, Weitere Einstellungen, Tastensperre, WLAN einrichten](../readme/2026/display_kontaktbogen_4.png)

**Geführt rückspülen:** Blindsieb mit Reiniger einsetzen, auf der Seite „Rückspülen“ **Start** tippen und dem Display folgen. Es zeigt immer nur einen Schritt und höchstens eine Zahl: „Hebel hoch“, „Spülen“ von 10 bis 1, „Hebel runter“, „Pause“ von 10 bis 1. Darunter steht, wie viele Züge mit Reiniger und wie viele klare fertig sind. Das kleine Display zeigt dabei „Spült“ statt der Shot-Zeit (ab ESP 0.4.11 mit neuem Displaysatz). Nach 5 Zügen mit Reiniger spülst du das Sieb aus und tippst „Weiter“, dann folgen 5 klare Züge. Das Vorbrühen setzt dabei aus und gilt danach wieder. Diese Züge zählen nicht in Statistik und Wartungszähler. Die Anleitung endet nach dem letzten Zug. Sie bricht auch ab, wenn du die Seite verlässt, länger als 20 s beziehst oder 3 Minuten lang den Hebel nicht anfasst.

## Lecksensor

Auf Wunsch schaltet die Maschine ab, wenn unter ihr Wasser steht. Das geht mit jeder R58 am Festwasser ab Hauptplatine 1.21, ab Werk ist es aus. An einer Maschine mit Wassertank geht es nicht, dort gehört derselbe Anschluss der Tanksonde.

**Was du brauchst:** zwei blanke Metallkontakte, zum Beispiel zwei Schrauben aus Edelstahl, je mit einem Kabel. Eine Platine oder ein eigenes Netzteil braucht es nicht.

**Anschließen,** nur bei gezogenem Netzstecker:

1. Die grüne Klemme **CN3** suchen. Liegt die Platine so vor dir, dass CN3 oben ist, zählst du von links: 1 = TAN (Tanksonde), 2 = LIV (Sonde im Dampfkessel), 3 = frei, 4 = Schalter am Hebel, 5 = REF (Masse). **Nie an Pol 2:** Dort misst die Maschine den Wasserstand im Kessel.
2. Den ersten Kontakt an **Pol 1**. Sitzt dort schon das Kabel der Tanksonde, nimmst du sie als ersten Kontakt. Lässt sie sich nicht herauslegen, ziehst du ihr Kabel ab und isolierst es, sonst löst Wasser im Tank den Alarm aus. Den zweiten Kontakt an **Pol 5**, das Kabel dort bleibt dran.
3. Beide Kontakte unter die Maschine legen, nah beieinander, ohne dass sie sich berühren. Nicht in die Tropfschale, die ist im Betrieb nass. Die Kabel mit mindestens 8 mm Abstand zu allem mit Netzspannung verlegen.
4. Deckel drauf. Netzstecker einstecken, die Maschine im Standby lassen und in der App unter **Einstellungen › Wasser und Bezug** den „Lecksensor“ einschalten. Das geht nur im Standby.
5. **Proben:** ein nasses Tuch über beide Kontakte legen. Nach etwa 3 Sekunden muss F14 kommen, auch im Standby. Ohne diese Probe weißt du nicht, ob er arbeitet: Trocken und nicht angeschlossen sehen für die Maschine gleich aus.

**Bei Wasser** gehen Pumpe, Ventile und Heizungen aus, auch mitten im Bezug und ohne WLAN. App und Display melden F14. Quittieren geht erst, wenn die Kontakte wieder trocken sind.

**Was er nicht kann:** Ist der Schlauch vor der Maschine undicht oder schließt ihr Einlassventil nicht, läuft das Wasser weiter. Dann hilft nur der Wasserhahn. Mit echten Kontakten ist die Funktion noch nicht erprobt.

## Kleines Display (Shot-Timer)

Zeigt eine Tasse beim Einschalten, beim Vorbrühen „Vorbrühen“ (ab Version 4; Version 3 zeigt dabei „Keine Daten“), große Sekunden während des Bezugs, danach die letzte Zeit (ab Werk 20 s) und Zustand mit Symbol und Wort. Haben die Kessel ihr Soll und läuft noch das Durchwärmen, steht dort „Vorwärmen“ mit Stoppuhr und Restzeit (ab Version 6 und ESP 0.3.5). Im Standby und ECO bleibt es dunkel. Kommt 2 Sekunden lang nichts an, zeigt es „Keine Daten“. Es braucht den ESP.

![Ansichten des Shot-Timers](../shot_timer/anzeigen.png)

Das Bild zeigt alle Zustände, die die Software des Displays kennt. „Entkalkt“ kommt auf der Originalplatine nicht vor.

## App (Weboberfläche)

Im selben WLAN unter `http://rocket.local`. Vier Reiter. Beim Wechseln lädt die App nicht neu, jeder Reiter behält Stand und Bildlauf.

| Reiter | Inhalt |
|---|---|
| Maschine | Zustand, Temperaturen, Ein und Standby, Aufheizzeit, letzter Shot, Zeitplan, Mühle |
| Kaffee | Rezepte und alle Zielmarken: Kaffeemenge, Zielgewicht, Shot-Ziel, Vorbrühen, Ende des Bezugs |
| Verlauf | „Bezüge“: jeder Shot mit Zeit, Gewicht und Bewertung. „Heizung“: beide Kessel über die Zeit, Aufheizen und „Strom“ |
| Einstellungen | Aussehen, Region, Temperaturen und Eco, Wasser und Bezug, Geräte (Displays, Mühle, Waagen), Erinnerungen, Verbindungen, Technik und Service, Sichern und Handbuch |

**Sprache und Einheiten:** Unter **Einstellungen › Region** wählst du die Sprache für großes Display, kleines Display und App und °C oder °F (App und großes Display) und bar oder psi (App), unabhängig von der Sprache.

**Uhrzeit** (ab ESP 0.3.5): auf derselben Seite, **Internet** mit Zeitzone oder **Manuell**.

<img src="../readme/2026/app_region.png" width="260" alt="App: Einstellungen, Seite Region mit Sprache, Einheiten und Uhrzeit">

**Zustand:** Senkst du einen Sollwert, steht dort „Kühlt ab“ statt „Heizt auf“.

**Eingriffe der Hauptplatine** (ab ESP 0.3.0): Setzt sie eine Heizung kurz aus, um einen Fühler zu prüfen, oder sperrt sie die Pumpe, steht das als ruhiger Hinweis auf der Seite Maschine und im Journal (**Einstellungen › Technik und Service › Entwickler › Werte und Journal**). Ein Fehler ist das nicht. Ab Hauptplatine 1.14 setzt beim Bezug und beim Milchschäumen keine Heizung mehr dafür aus.

**Strom** (Verlauf › Heizung, ab ESP 0.3.0): Verbrauch heute und der letzten Tage, aufgeteilt in Aufheizen, Warmhalten und Bezüge, mit Strompreis auch in Euro. Die Hauptplatine misst keinen Strom. Die Werte sind **geschätzt** aus der Heizleistung, der Pumpe und dem Ruheverbrauch, du kannst sie anpassen.

<img src="../readme/2026/app_strom.png" width="260" alt="App: Verlauf, Seite Strom">

**Beide Heizungen zugleich** (ab Hauptplatine 1.12): unter **Einstellungen › Temperaturen und Eco** erlaubst du es und wählst, wie viel Watt höchstens zusammen. Höchstens sind es beide Heizungen voll, bei 2 × 1.400 W also 2.800 W. Ab Werk heizt nie beides gleichzeitig. Ändern geht nur im Standby. Prüfe vorher, was Steckdose und Sicherung deines Stromkreises vertragen.

Unter **Technik und Service**: Software der Hauptplatine, Einrichtung, Fehler mit Ursachen und Prüfschritten, Diagnose, Service (Ausgänge einzeln schalten, nur im Standby), Regler. Ab Hauptplatine 1.12 schwingt der Regler nach einem Bezug kaum noch über.

Unter **Zeitplan** (auf der Seite Maschine): Pläne nach Wochentagen und „Abwesend“. Ab Werk gibt es keine Pläne. Der Kalender am großen Display und der Zeitplan gehören zusammen.

Bis zu 20 Rezepte, 500 gespeicherte Bezüge. Verlauf, Bezüge und Tageswerte überstehen Neustarts.

## Durchwärmen und Aufheizen

App und großes Display sagen, wie lange es etwa noch dauert. Sind alle Temperaturen erreicht, läuft das Durchwärmen (0 bis 60 Minuten, ab Werk 10), bis Brühgruppe und Tassen warm sind. War die Maschine noch warm, entfällt es.

## Mühle

Wahlweise über eine smarte Steckdose im eigenen WLAN (Shelly, auch mit shelly-homekit, Meross, Tasmota, Matter), ohne Cloud. Einrichten unter **Einstellungen › Geräte › Mühle**. Regeln: Einschalten von Hand, mit der Maschine, wenn durchgewärmt oder nur zum Mahlen; Ausschalten mit dem Standby. „Nur zum Mahlen“ schaltet sie im geführten Kaffee beim Schritt „Mahlen“ ein. Nach dem Wiegen läuft sie noch so lange weiter, wie du beim Nachlaufen einstellst (0 bis 300 s, ab Werk 60), falls etwas fehlt; 0 geht sie beim Abnehmen sofort aus. Mit dem Hebel geht sie sofort aus. Meross ohne Konto: Taste an der Steckdose halten, bis die LED gelb und grün blinkt, dann „Steckdose anlernen“ antippen. Der ESP ist dafür etwa eine Minute nicht erreichbar. Danach ist die Steckdose nicht mehr in der Meross-App, in Apple Home erscheint sie als „Mühle“ über die Rocket. Soll sie in der Meross-App bleiben: „Schlüssel von Hand eingeben“. Matter, auch aus Apple Home: „Matter“ wählen und den Code aus „Kopplungsmodus aktivieren“ eintragen, die Steckdose bleibt in Apple Home. Geschaltet wird immer direkt im WLAN. Am besten der Steckdose im Router eine feste Adresse geben. Erprobt mit einer Tapo P110M über Matter, die anderen Wege noch nicht an echten Steckdosen. Ohne den Server von Meross blinkt sie womöglich dauernd grün.

## Waage

Ab ESP 0.4.0 und Hauptplatine 1.16. Einrichten: **Einstellungen › Geräte › Waage unter der Tasse › Waage suchen**, dann die gefundene antippen. Es gehen eine Half Decent Scale im WLAN und eine umgebaute Timemore mit eigener Software ([Bauplan](https://github.com/SchwabJ/Timemore-Waage)).

- **Direktfunk** (ab ESP 0.4.8, in Erprobung): Eine umgebaute Waage mit passender Software funkt ohne Router direkt zur Maschine. Sie steht nach „Waage suchen“ als „Direktfunk“ in der Liste. Der Weg über das WLAN bleibt.
- **Das Rezept bestimmt:** Kaffeemenge, Zielgewicht (Ausbeute), Zeit von–bis und das Ende des Bezugs: „Gewicht“, „Brew Ratio“, „Zeit“ oder „Was zuerst eintritt“. Die Zeitgrenze ist das „bis“ des Shot-Ziels. Ohne aktives Rezept stellst du dieselben Werte oben im Reiter Kaffee ein, ab Werk ist das Ende „Aus“.
- **Taste oben links am großen Display** (ab ESP 0.4.5): schaltet die Waage ein und aus. Gefüllt heißt an, „?“ heißt nicht erreichbar. In der App steht derselbe Schalter auf der Startseite.
- **Von selbst** geht sie mit dem Hebel an, wenn das Rezept nach „Gewicht“, „Brew Ratio“ oder „Was zuerst eintritt“ endet.
- **Brew Ratio** (ab ESP 0.4.14): Im Rezept stellst du das Verhältnis ein, zum Beispiel 1 : 2. Auf der Startseite tippst du auf die Zeile mit dem Namen des Rezepts (ohne aktives Rezept „Dosis“) und trägst ein, was gewogen wurde, das Ziel in der Tasse folgt. Mit Siebträger auf der Waage trägst du einmal sein Leergewicht ein: 428,5 g − 410 g sind 18,5 g Kaffee, bei 1 : 2 also 37 g. Mit einer zweiten Waage im WLAN geht es ab ESP 0.4.15 ohne Tippen: Du stellst den gefüllten Siebträger auf die eingeschaltete Waage, die Maschine übernimmt die Dosis von selbst. Am Display steht dasselbe im Rezept hinter der Zeile „Menge“.
- **Geführter Kaffee von Hand** (ab ESP 0.4.21): Hast du schon gemahlen oder die Waage gerade nicht zur Hand, tippst du auf „Weiter“ und bist beim Hebel. Mit − und + darüber stellst du vorher die Kaffeemenge in Schritten von 0,1 g ein, das Ziel in der Tasse folgt. Die Menge gilt nur für diesen Kaffee.
- **Siebträger:** Bis zu sechs hast du mit Namen und Leergewicht gespeichert, die Maschine erkennt den aufgelegten am Gewicht. Wiegst du einen unbekannten leer und danach mit Kaffee, merkt sie ihn sich ab ESP 0.4.21 von selbst als „Siebträger 1“, „Siebträger 2“ und so weiter. Umbenennen, neu wiegen und löschen kannst du ihn in der App unter **Einstellungen › Geräte › Waage für den Siebträger**.
- **Akkuwarnung** (beide Waagen ab ESP 0.4.24): Ist der Akku einer Waage fast leer (höchstens ein Feld, kein Ladekabel), steht das oben in der App und im geführten Kaffee am großen Display, je mit der Waage, um die es geht. Den Stand zeigt die App unter **Einstellungen › Geräte** bei der jeweiligen Waage, dort lässt sich die Warnung für beide abschalten. Die Waage muss ihren Akku melden: Das kann eine umgebaute Timemore im WLAN, die Half Decent Scale und der Direktfunk nicht. Eine Waage am Dauerstrom zeigt nichts an.
- **Ohne Waage beziehen:** im Rezept unter „Ende“ „Von Hand“ oder „Zeit“ wählen. Das Rezept bleibt aktiv, sein Zielgewicht gespeichert.
- **Ablauf:** Tasse auf die Waage, Hebel hoch. Die Waage geht an, die Pumpe stoppt von selbst. Danach den Hebel herunter, erst dann hört das Tropfen ganz auf.
- **Im Bezug** änderst du am großen Display und in der App das Ziel oder schaltest „Automatik“ aus. Dann endet er nur am Hebel.
- **Nachtropfen:** Die Maschine stoppt früher und lernt mit jedem Bezug, um wie viel. Der erste Bezug darf mehrere Gramm danebenliegen, die nächsten zwei, drei noch ein wenig. Geht der Hebel runter, zählt ab da nichts mehr: Das Wasser aus der Brühgruppe spritzt auf den Träger, nicht in die Tasse. Lässt du ihn oben, ist gewogen, sobald kein Strahl mehr läuft; die letzten Tropfen zählen nicht.
- **Ausschalten:** 2 min nach dem Bezug oder nachdem du sie selbst eingeschaltet hast, einstellbar. Mit dem Standby sofort.
- **Mahlempfehlung** (ab ESP 0.4.20): Nach dem Bezug steht am großen Display und in der App, was du beim nächsten Kaffee ändern kannst, zum Beispiel „Mehr Kaffeemehl“ oder „Feiner mahlen“. Es ist immer nur eins, das Kaffeemehl geht vor. An, aus und ab welcher Abweichung stellst du unter **Einstellungen › Geräte › Mühle** bei „Nach dem Bezug“ ein (bis ESP 0.4.24 bei der Waage unter der Tasse).
- **Eigener Name** (ab ESP 0.4.20): unter **Einstellungen › Geräte** die Waage öffnen und die Zeile „Name“ antippen, bei beiden Waagen. Ab ESP 0.4.25 heißt auch die Waage selbst so, wenn sie die eigene Software hat, und ihre Seite öffnet sich unter dem neuen Namen: aus „Waage groß“ wird `http://waage-gross.local`. Leer gelassen gilt wieder der Name, mit dem sich die Waage meldet. Den Namen der Waage unter der Tasse zeigt auch das große Display unter „Geräte“.
- **Fällt die Waage aus,** läuft der Bezug weiter, der Grund steht beim Bezug unter Verlauf. Bei „Brew Ratio“ und „Was zuerst eintritt“ endet er dann nach der Zeit im Rezept (Brew Ratio ab ESP 0.4.21), bei „Gewicht“ mit dem Hebel.

## WLAN

**Erstes Einrichten:** Die Maschine öffnet ein eigenes WLAN „Rocket-R58-XXXX“. Verbinde dich und öffne die angezeigte Seite. Solange die Maschine noch nie in einem WLAN war und nichts gekoppelt ist, ist dieses Netz offen, und dein WLAN-Passwort geht unverschlüsselt darüber. Richte sie deshalb zügig ein, wenn niemand Fremdes in Funkreichweite ist.

**Danach** ist das eigene WLAN nur noch mit Passwort da. Name, Passwort und QR-Code zeigt das große Display.

- **Bluetooth** braucht die Maschine nur für die erste Kopplung mit Apple Home, danach ist es aus. Das WLAN läuft dann außer im Standby ohne Stromsparen, das hilft der Waage. Ganz ausschalten: in der App unter **Einstellungen › Verbindungen**.
- **WLAN ändern:** am Display unter ⓘ › „WLAN ändern“. Das eigene WLAN ist dann 15 Minuten lang eingeschaltet, mit Passwort.
- Ohne Kopplung mit Apple Home öffnet es sich auch von selbst, wenn das Heimnetz 60 s fehlt. Ist die Maschine gekoppelt, öffnet es sich nur auf deinen Wunsch.
- Ein neues Netz übernimmt die Maschine erst, wenn die Verbindung wirklich steht. Sonst bleibt das alte.

## Apple Home und Matter

Der ESP ist eine Matter-Bridge. Apple Home zeigt beim Koppeln jeden Eintrag mit Namen: „Rocket“ (Ein und Standby, „Hey Siri, Rocket einschalten“), „Kaffeekessel“, „Dampfkessel“, „Bereit“ (geschlossen = durchgewärmt, offen = noch nicht). Wartung und „Netzstecker ziehen“ stehen in der App und an den Displays, nicht in Home.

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
- Nach mehreren falschen Eingaben muss die Anmeldung kurz warten, und zwar für alle Geräte gemeinsam.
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
