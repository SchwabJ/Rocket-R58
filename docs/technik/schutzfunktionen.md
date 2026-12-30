# Schutzfunktionen

Diese Seite beschreibt, was die eigene Software der Hauptplatine überwacht und was sie nicht kann.

**Zuerst das Wichtigste:**

- Klebt ein SSR (der elektronische Schalter einer Heizung), kann die Platine die Heizung **nicht** trennen. Sie kann es nur melden. Dann hilft: Netzstecker ziehen.
- Dahinter schützen nur die mechanischen Teile der Maschine: Sicherheitsthermostate und Sicherheitsventil.
- Es gibt auf der Originalplatine kein Hauptrelais und keine Strommessung.
- Die Software ist an genau einer Maschine erprobt.

## Wer schützt

Alle Schutzfunktionen laufen auf der Hauptplatine. ESP, App und Display dürfen nur bitten. Sie können die festen Grenzen nicht aufheben, solange die Software der Hauptplatine nicht ausgetauscht wird.

„Alles aus“ bedeutet: Zustand FEHLER, alle Lasten werden im selben 10-ms-Takt abgeschaltet. Nach dem Quittieren steht die Maschine im Standby. Quittiert wird mit „OK“ am Display oder in der App. Solange die Ursache besteht, lehnt die Hauptplatine das ab.

## Fehler und Schwellen

Die Werte stammen aus `firmware/original/kern/` (`or_waechter.c`, `or_kern.c`, `or_service.c`).

| Nummer | Bedeutung | Schwelle | Quittieren |
|---|---|---|---|
| F01, F02 | Temperaturfühler Kaffee bzw. Dampf offen oder kurzgeschlossen | nach 0,5 s, auch im Standby | wenn der Wert wieder stimmt |
| F04 | Kaffeekessel zu heiß | feste Grenze 105 °C (einstellbar nur nach unten) | 5 °C unter der Grenze |
| F05 | Dampfkessel zu heiß | feste Grenze 132 °C (einstellbar nur nach unten) | 5 °C unter der Grenze |
| F06, F07 | Kessel wird nicht warm | 120 s bei mindestens 80 % Leistung unter 2 °C Anstieg (bei 50 bis 79 % nach 240 s), dazu eine Prüfung auf einen gelösten Fühler | erst nach 30 min |
| F08, F09 | Kessel heizt zu schnell (Trockengang) | mehr als 10 °C über dem Dreifachen der erwarteten Rate, aufsummiert | ja |
| F10, F11 | SSR schaltet nicht ab | Temperatur steigt, obwohl die Heizung aus ist (nach 30 s, Fenster 20 s). Dampfkessel zusätzlich: ab 90 °C ohne Heizung in 2 min keine 0,2 °C kälter | nur nach Netz aus und ein |
| F12 | Kessel füllt nicht (Füllzeit überschritten) | Höchstfüllzeit, ab Werk 30 s, einstellbar 20 bis 180 s. Ab 1.12 gilt sie auch, wenn der heiße, volle Kessel im Betrieb auf einmal viel Wasser verliert (Servicehahn, Heißwasser), aber nur bei Dampf-Soll ab 110 °C und nur, wenn die Sonde davor 60 s am Stück nass war. Sonst und bis 1.10 höchstens 10 s je Nachfüllung. Alles Nachfüllen zusammen höchstens 60 s in jeder Stunde | Display fragt „Weiter füllen?“. Ab 1.12 wirken „Ja“ und „Nein“ am Display immer |
| F13 | Wassersonde liefert nichts Brauchbares | 10 s | ja |
| F14 | Wasser unter der Maschine (Lecksensor, ab Hauptplatine 1.21, ab Werk aus) | 3 s nass, alles aus. Übersteht Netz aus nicht, meldet sich nach dem Einschalten neu | wenn die Sonde trocken ist |
| F19 | Tank leer (nur bei Wasserquelle „Tank“) | Pumpe gesperrt | verriegelt nicht |
| F20 | Neustart durch Watchdog oder Unterspannung | sofort | ja |
| F21 | Einrichtung nicht abgeschlossen | keine Last läuft | Einrichtung abschließen |
| F22 | Einstellungen beschädigt, Werkswerte gelten | Prüfsumme alle 10 s | ja |
| F25 | Pumpe macht Pause oder Hebel steht noch oben | Pumpenlaufzeit überschritten | geht von selbst weg |

F04, F05, F06 und F08 bis F11 stehen nach Netz aus und ein wieder an, bis sie quittiert sind. Gemerkt wird dabei nur der schwerste.

## Weitere Schutzmaßnahmen

- **Ab Werk nie beide Heizungen gleichzeitig.** Heizen beide, wechseln sie sich ab. Ab 1.12 kannst du in der App erlauben, dass beide zugleich heizen (Einstellung `heiz_summe_prozent`, nur im Standby änderbar), höchstens beide voll, bei 2 × 1.400 W also 2.800 W. Steckdose und Sicherung müssen das tragen. Nach 120 s zugleich folgen 60 s Pause, in der sie sich wieder abwechseln. Die Temperaturgrenzen gelten unverändert.
- **Kaffee-Soll** höchstens 100 °C (ab 1.12, davor 98 °C). Die feste Grenze F04 bleibt 105 °C.
- **Kontrollpause:** Bleibt ein Fühlerwert trotz Heizung stehen oder fällt er, setzt die Heizung kurz aus. So zeigt sich, ob der Fühler noch am Kessel sitzt. Ab 1.12 kommt beim Kaffeekessel zuerst ein kurzer Kontrollpuls, und eine Pause endet, sobald der Fühler den Beweis liefert. Beim dritten Mal ohne Wirkung kommt F06 oder F07. Ab 1.17 bekommt der Dampfkessel dafür mehr Zeit, wenn gerade kaltes Wasser nachgelaufen ist: Er darf über den Servicehahn ganz leer laufen. Die App zeigt solche Eingriffe im Journal.
- **Kaltstart:** Ist der Kaffeefühler unter 80 °C, heizt zuerst nur der Kaffeekessel. Steigt der andere Fühler, sind die Stecker vertauscht: Standby, Einrichtung neu.
- **Vor dem ersten Heizen** muss die Einrichtung bestanden sein. Sie fragt, ob Wasser aus der Brühgruppe kommt, und ordnet die Heizungen zu (höchstens 10 s je Versuch).
- **Service:** Ausgänge einzeln schalten geht nur mit Zeitgrenze (Wasser 5 s, Heizung 2 s je Befehl). Reißt die Verbindung ab, ist alles aus.
- **Standby:** Ohne ESP und Display nach 15 Minuten. Auto-Standby ab Werk nach 120 Minuten (auf 0 gestellt ist er aus). ECO ist ab Werk aus; eingeschaltet geht die Maschine 90 Minuten nach dem letzten Bezug oder der letzten Bedienung in Standby.
- **Chip:** Hardware-Watchdog, Prüfsumme über das Programm, Stapel- und Ausgangsprüfung.
- **Update:** Bei F04, F05, F10 und F11 lehnt die Hauptplatine ein Update ab. Während eines Updates sind alle Lasten aus.
- **Hinweise vom ESP** (nur mit Wi-Fi-Modul): „Füllventil prüfen“ und „Wassersonde prüfen“.

## Was die Software nicht kann

- Ein klebendes SSR abschalten.
- Eine falsch messende Wassersonde überstimmen. Wer bei „Weiter füllen?“ mit Ja antwortet, obwohl der Kessel voll ist, kann ihn zum Überlaufen bringen. Die Höchstfüllzeit deshalb nur so hoch stellen wie nötig (ab Werk 30 s). Ab 1.12 gilt das auch ohne „Ja“: Meldet die Sonde im heißen, vollen Kessel plötzlich dauernd trocken, füllt die Maschine bis zur Höchstfüllzeit, bevor sie fragt. Am Modell sind das bei 30 s 0,75 bis 1,6 l, bei 45 s 1,1 bis 2,4 l. Frei sind nur etwa 0,4 l, der Kessel kann also überlaufen.
- Ein mechanisch hängendes Ventil oder ein klebendes Pumpenrelais beheben.
- Merken, dass der Wasserhahn zu ist. Die Pumpe läuft dann im Bezug bis zu 120 s trocken.
- Einen zu hohen Widerstand im Fühlerstecker erkennen. Er lässt die Temperatur zu niedrig erscheinen.
- Jeden gelösten Fühler erkennen. In einigen Fällen aus dem Rechenmodell kommt kein Fehler. Dasselbe gilt, wenn der Kaffeefühler lose ist und zugleich etwas die Maschine minutenlang alle paar Sekunden aus- und einschaltet.
- Einen Ton ausgeben. Meldungen erscheinen am Display, in der App und in Apple Home.

## Netz und Zugriff

Ohne Kennwort kann jedes Gerät im Heimnetz die Maschine bedienen und Software aufspielen. Setz eines unter **Einstellungen › Verbindungen › Kennwort** und gib die Maschine nie ins Internet frei. Was das Kennwort schützt, steht in der [Bedienung](../anleitung/bedienung.md#kennwort). Die Schutzabschaltungen oben gelten auch ohne Kennwort, aber nur mit dieser Software: Der Lader prüft beim Aufspielen, ob eine Datei heil ist, nicht, von wem sie kommt. Ohne Kennwort könnte also jedes Gerät im Heimnetz eine andere Software ohne Schutz aufspielen.

## Sicherheitsthermostate und Ventil

Auf der erprobten Maschine sitzt je Kessel ein Kontaktthermostat. **Beide liegen im Heizkreis** (stromlos geprüft). Klebt ein Heizungsschalter, trennt der Thermostat die Heizung, wenn der Kessel zu heiß wird.

Wer nachbaut, misst **beide** selbst, siehe [Anleitung](../anleitung/aufsetzen.md#64-sicherheitsthermostate), Schritt 6.4. Liegt ein Thermostat nicht im Heizkreis, sollte nicht mit dieser Software geheizt werden.

Die Software nimmt an, dass das Sicherheitsventil bei 1,8 bar öffnet, das sind rund 131 °C. F05 (132 °C) käme dann erst nach dem Ventil. Nachgemessen ist das nicht. Offen ist also, bei welchem Druck es heute öffnet und bei welcher Temperatur die eingebauten Thermostate trennen.

## Grenzen des Belegs

- Viele Zahlen zu den Fehlerfällen stammen aus einem Rechenmodell mit angenommenen Verlusten und Fördermengen. Sie zeigen die Größenordnung, nicht das Verhalten der Maschine aufs Grad.
- Die Temperaturkennlinie wurde an der erprobten Maschine gegen die Anzeige der Originalsoftware abgeglichen.
- Ein langsamer Anstieg der 5-V-Versorgung könnte als Unterspannung gemeldet werden (F20).

## Wie getestet wird

- Tests am Rechner: Jede Überwachung hat eingespeiste Fehler (`firmware/original/test/or_test.c`, `sicher_test.c`, `service_test.c`, Zufallsläufe in `zufall_test.c`).
- Dazu läuft das Programm im Chip-Simulator (ucsim) und gegen ein nachgebautes Registermodell des Chips.
- Befehle: [bauen_und_testen.md](bauen_und_testen.md).

Ein Test am Rechner ersetzt keine Prüfung an der Maschine.
