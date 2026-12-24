// Restzeit zum Durchwärmen als „mm:ss“, die zwischen zwei Meldungen der Maschine selbst weiterläuft. Ohne DOM, geprüft in
// werkzeuge/simulator/tests/test_web_stellen.py.
export function durchUhr() {
  let rest = null, ende = 0;
  return (rest_s, jetzt) => {
    if (rest_s == null) { rest = null; return null; }   // läuft nicht (auch: angehalten)
    if (rest_s !== rest) { rest = rest_s; ende = jetzt + rest_s * 1000; }
    const s = Math.max(0, Math.ceil((ende - jetzt) / 1000));
    return [Math.floor(s / 60), s % 60].map(x => String(x).padStart(2, "0")).join(":");
  };
}
