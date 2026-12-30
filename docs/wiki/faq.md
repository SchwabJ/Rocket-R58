## Vor dem Nachbau

### Kann ich zurück zur Originalsoftware?

Nein. Der Chip ist gegen Auslesen gesperrt, das erste Aufspielen löscht Rockets Software endgültig. Zurück führt nur eine neue Originalplatine. Bis zum Löschen kannst du jederzeit aufhören.

### Passt das auf meine R58?

Erprobt ist genau eine Maschine. Vergleiche Platinennummer, Chip und Stecker, bevor du etwas bestellst: [Passt sie auf meine Maschine?](wiki:Passt-sie-auf-meine-Maschine)

### Geht das mit Wassertank?

Der Betrieb mit Tank ist nicht erprobt. Bitte nicht auf gut Glück aufspielen, sondern [als Tester melden](https://github.com/SchwabJ/Rocket-R58/issues/new?title=Tester%3A%20R58%20mit%20Wassertank).

### Muss ich löten?

Ja. Die kleinen Bauteile der Trägerplatine setzt der Fertiger. Den ESP32-S3-Zero und die Litzen lötest du selbst. Fehlen auf der Hauptplatine R16 und R17, lötest du auch dort.

### Brauche ich einen Mac?

Erprobt ist der Weg nur auf einem Mac. Linux und Windows sind nicht erprobt, einige Skripte brauchen macOS.

### Darf ich Platinen oder Module verkaufen?

Nein. Privat nachbauen, ändern und teilen ist erlaubt, Geld damit verdienen nicht. Siehe [Haftung und Lizenz](wiki:Haftung-und-Lizenz).

## Im Alltag

### Brauche ich ein Konto oder eine Cloud?

Nein. Die App läuft in der Maschine und braucht keinen App Store.

### Läuft die Maschine auch ohne WLAN?

Ja. Die Hauptplatine heizt, bezieht, füllt und schützt allein. Was ohne ESP fehlt, zeigt die Tabelle unter [Bedienung am großen Display](wiki:Bedienung-am-großen-Display#was-ohne-esp-oder-display-geht).

### Was ist, wenn ein Heizungsrelais klebt?

Die Software kann die Heizung dann nicht abschalten, nur melden. Zieh den Netzstecker. Dahinter schützen die Sicherheitsthermostate und das Sicherheitsventil.

### Warum warnt Apple Home vor einem nicht zertifizierten Gerät?

Die Maschine ist ein Eigenbau mit Test-Kennungen. Bestätige die Warnung, siehe [Smart Home](wiki:Smart-Home).

### Ich habe das Kennwort vergessen.

Maschine von Hand in Standby schalten, dann den Hebel dreimal innerhalb von 10 Sekunden anheben.

### Woher kommt die Zahl beim Stromverbrauch?

Sie ist aus der Heizleistung, der Pumpe und dem Ruheverbrauch geschätzt. Die Hauptplatine misst keinen Strom.

### Nach kurzem Aus und Ein ist die App weg.

Das ist ein bekannter Fehler: Der ESP bleibt manchmal beim Start hängen. Ausschalten, 10 Sekunden warten, einschalten. Kaffee und Dampf laufen auch so weiter.
