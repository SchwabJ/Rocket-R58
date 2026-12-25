// Seite eines Reiters am Leben halten: Beim Verlassen stoppt sie ihre Uhren und Anfragen (abbauen), ihr Stand bleibt. Beim
// Wiederkommen baut dieselbe Seite in einen neuen Behälter auf: Sie zeichnet sofort den letzten Stand und holt frisch nach.
// Ohne DOM, damit sich die Reihenfolge mit node prüfen lässt.
// Als eines der ersten Module von app.js geladen: Die Sprache steht, bevor etwas gezeichnet wird.
import "./sprache.js";

/** seite: { aufbauen(huelle), abbauen?() }. */
export function halten(seite) {
  let aktiv = false, laeuft = null, huelle = null;
  const ab = () => { try { seite.abbauen?.(); } catch (e) { console.error(e); } };
  return {
    seite,
    /** Behälter für den nächsten Aufruf von betreten(): solange der Aufbau läuft, der bisherige. */
    huelle: neu => laeuft ? huelle : neu,
    betreten(h) {
      aktiv = true;
      if (laeuft) return laeuft;   // der Aufbau läuft noch: keinen zweiten daneben stellen, er läuft einfach weiter
      huelle = h;
      let p;
      try { p = Promise.resolve(seite.aufbauen(h)); } catch (e) { p = Promise.reject(e); }
      const ende = gelungen => { laeuft = null; if (!aktiv || !gelungen) ab(); };
      laeuft = p.then(() => ende(true), e => { ende(false); throw e; });
      return laeuft;
    },
    // Im Aufbau erst an dessen Ende abbauen: Kommt man vorher zurück, bleiben offenes Blatt und Eingaben unberührt
    verlassen() { aktiv = false; if (!laeuft) ab(); },
  };
}
