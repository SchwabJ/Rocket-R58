"""Halten-zum-Schalten (firmware/n/web/halten.js): AUS kommt immer hinterher, egal wie AN ausgeht. Dahinter hängen Pumpe und
Heizungen. Der Ablauf läuft ohne Browser in node, mit gestellter Uhr und einer Gegenstelle, die jede Anfrage einzeln beantwortet."""
import json
import pathlib
import subprocess
import unittest

WEB = pathlib.Path(__file__).resolve().parents[3] / "firmware/n/web"

# Gestellte Uhr und Gegenstelle. anfragen[] = { an, opt, ja(antwort), nein(status, text) }, lauf(ms) stellt die Uhr weiter.
RAHMEN = """
const { halter, halteAktiv } = await import(%s);
let t = 1000; const wecker = []; const anfragen = []; const stand = [];
const uhr = { jetzt: () => t, stellen: (f, ms) => { const w = { f, um: t + ms }; wecker.push(w); return w; }, weg: w => { const i = wecker.indexOf(w); if (i >= 0) wecker.splice(i, 1); } };
const ruhe = async () => { for (let i = 0; i < 20; i++) await null; };
const lauf = async ms => { const ziel = t + ms; for (;;) { await ruhe(); const w = wecker.filter(x => x.um <= ziel).sort((a, b) => a.um - b.um)[0]; if (!w) break; uhr.weg(w); t = Math.max(t, w.um); w.f(); } t = ziel; await ruhe(); };
const taste = (name = "pumpe") => halter({ uhr, melden: s => stand.push({ ...s, name }), senden: (an, opt = {}) => new Promise((ok, f) => {
  const a = { an, name, keepalive: !!opt.keepalive, um: t, ja: d => ok(d), nein: (status, text = "x") => f(Object.assign(new Error(text), { status })) };
  opt.signal?.addEventListener("abort", () => { a.abgebrochen = true; a.nein(0, "abgebrochen"); });
  anfragen.push(a); }) });
const phasen = () => stand.map(s => s.phase);
const letzter = () => stand[stand.length - 1];
const raus = () => anfragen.map(a => (a.an ? "AN" : "AUS") + (a.keepalive ? "!" : ""));
const zeigen = o => console.log(JSON.stringify(o));
"""


def node(code):
    quelle = RAHMEN % json.dumps((WEB / "halten.js").as_uri()) + code
    r = subprocess.run(["node", "--input-type=module", "-e", quelle], capture_output=True, text=True, timeout=30)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


class Halten(unittest.TestCase):
    def test_druecken_und_loslassen(self):
        r = node("""const a = taste(); a.druecken(); await ruhe(); const vor = raus(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await lauf(700);
          const an = letzter(); a.loslassen(); await ruhe(); const nach = raus(); anfragen[1].ja({ an: false, rest_ms: 0 }); await ruhe();
          zeigen({ vor, an, nach, phasen: phasen(), frei: !halteAktiv() });""")
        self.assertEqual(["AN"], r["vor"])
        self.assertEqual("an", r["an"]["phase"])
        self.assertEqual(4300, r["an"]["rest_ms"])   # Restzeit aus der Antwort, läuft mit
        self.assertEqual(["AN", "AUS"], r["nach"])
        self.assertEqual("wartet", r["phasen"][0])
        self.assertEqual(["endet", "aus"], r["phasen"][-2:])
        self.assertTrue(r["frei"])

    def test_loslassen_vor_der_antwort(self):
        """AUS überholt AN nie: Es geht erst hinaus, wenn die Antwort auf AN da ist, dann aber sofort."""
        r = node("""const a = taste(); a.druecken(); a.loslassen(); await lauf(300); const vor = raus(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe();
          zeigen({ vor, nach: raus(), nie_an: !phasen().includes("an") });""")
        self.assertEqual({"vor": ["AN"], "nach": ["AN", "AUS"], "nie_an": True}, r)

    def test_an_ohne_antwort(self):
        """„Keine Verbindung“ heißt nicht „nicht angekommen“: trotzdem AUS, und zwar zweimal bestätigt (AN kann verspätet ankommen)."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].nein(0); await ruhe(); const nach = raus(); anfragen[1].ja({ an: false, rest_ms: 0 }); await ruhe();
          const halb = letzter().phase, gesperrt = halteAktiv(); await lauf(1000); const zweites = raus(); anfragen[2].ja({ an: false, rest_ms: 0 }); await ruhe();
          zeigen({ nach, halb, gesperrt, zweites, ende: letzter(), frei: !halteAktiv() });""")
        self.assertEqual(["AN", "AUS"], r["nach"])
        self.assertEqual("endet", r["halb"])
        self.assertTrue(r["gesperrt"])
        self.assertEqual(["AN", "AUS", "AUS"], r["zweites"])
        self.assertEqual("abgelehnt", r["ende"]["phase"])   # sicher aus, aber es hat nie geschaltet
        self.assertTrue(r["frei"])

    def test_an_abgelehnt(self):
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].nein(409, "Erst Service einschalten"); await lauf(3000);
          zeigen({ raus: raus(), ende: letzter(), frei: !halteAktiv() });""")
        self.assertEqual(["AN"], r["raus"])
        self.assertEqual("abgelehnt", r["ende"]["phase"])
        self.assertEqual("Erst Service einschalten", r["ende"]["text"])
        self.assertTrue(r["frei"])

    def test_an_mit_geraetefehler(self):
        """Ab 500 ist offen, ob geschaltet wurde: AUS hinterher."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].nein(503); await ruhe(); zeigen(raus());""")
        self.assertEqual(["AN", "AUS"], r)

    def test_aus_scheitert(self):
        """AUS wird wiederholt; bleibt es unbestätigt, steht das deutlich da, mit der Zeit, nach der das Mainboard selbst abschaltet."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await lauf(1000); a.loslassen(); await ruhe();
          for (let i = 1; i <= 3; i++) { anfragen[i].nein(0); await lauf(400); }
          const mitten = letzter(), gesperrt = halteAktiv(), b = taste("ventil_netz").druecken(); anfragen[4].ja({ an: false, rest_ms: 0 }); await ruhe();
          zeigen({ raus: raus(), mitten, gesperrt, b, ende: letzter().phase, frei: !halteAktiv() });""")
        self.assertEqual(["AN", "AUS", "AUS", "AUS", "AUS"], r["raus"])
        self.assertEqual("unbestaetigt", r["mitten"]["phase"])
        self.assertGreater(r["mitten"]["rest_ms"], 0)
        self.assertLess(r["mitten"]["rest_ms"], 4000)
        self.assertTrue(r["gesperrt"])
        self.assertFalse(r["b"])
        self.assertEqual("aus", r["ende"])
        self.assertTrue(r["frei"])

    def test_aus_nie_bestaetigt(self):
        """Nach Ablauf der Restzeit ist Schluss mit Wiederholen, die Sperre fällt, die Meldung bleibt."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe(); a.loslassen(); await ruhe();
          for (let i = 1; i < 40 && halteAktiv(); i++) { anfragen[i]?.nein(0); await lauf(400); }
          const n = raus().length; await lauf(20000); zeigen({ ende: letzter(), frei: !halteAktiv(), mehr: raus().length - n, viele: n > 5 });""")
        self.assertEqual("unbestaetigt", r["ende"]["phase"])
        self.assertEqual(0, r["ende"]["rest_ms"])
        self.assertTrue(r["frei"])
        self.assertEqual(0, r["mehr"])
        self.assertTrue(r["viele"])

    def test_nur_einer(self):
        r = node("""const a = taste("pumpe"), b = taste("ssr_kaffee"); const eins = a.druecken(), zwei = b.druecken(), nochmal = a.druecken(); b.loslassen(); await ruhe();
          zeigen({ eins, zwei, nochmal, raus: anfragen.map(x => x.name) });""")
        self.assertEqual({"eins": True, "zwei": False, "nochmal": False, "raus": ["pumpe"]}, r)

    def test_zeit_abgelaufen(self):
        """Bei 0 gilt der Ausgang als aus, auch wenn der Finger liegen bleibt. Es wird nie von selbst verlängert."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await lauf(5100); const nach = raus();
          anfragen[1].ja({ an: false, rest_ms: 0 }); await lauf(3000); a.loslassen(); await lauf(1000); zeigen({ nach, raus: raus(), ende: letzter().phase });""")
        self.assertEqual(["AN", "AUS"], r["nach"])
        self.assertEqual(["AN", "AUS"], r["raus"])
        self.assertEqual("aus", r["ende"])

    def test_ohne_restzeit_kein_erfundener_wert(self):
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true }); await lauf(100); zeigen(letzter());""")
        self.assertEqual("an", r["phase"])
        self.assertIsNone(r["rest_ms"])


class AusNurMitBestaetigung(unittest.TestCase):
    """„Aus“ steht nur da, wenn das Gerät es sagt (an === false). Alles andere heißt: weiter senden und „nicht bestätigt“ zeigen."""

    def _unklar(self, antwort):
        return node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await lauf(500); a.loslassen(); await ruhe();
          for (let i = 1; i <= 3; i++) { anfragen[i].ja(%s); await lauf(400); }
          const mitten = letzter(), gesperrt = halteAktiv(), je_aus = phasen().includes("aus"); anfragen[4].ja({ an: false, rest_ms: 0 }); await ruhe();
          zeigen({ raus: raus(), mitten: mitten.phase, gesperrt, je_aus, ende: letzter().phase, frei: !halteAktiv() });""" % antwort)

    def test_antwort_sagt_an(self):
        self.assertEqual({"raus": ["AN", "AUS", "AUS", "AUS", "AUS"], "mitten": "unbestaetigt", "gesperrt": True, "je_aus": False, "ende": "aus", "frei": True},
                         self._unklar("{ an: true, rest_ms: 900 }"))

    def test_antwort_leer(self):
        self.assertEqual({"raus": ["AN", "AUS", "AUS", "AUS", "AUS"], "mitten": "unbestaetigt", "gesperrt": True, "je_aus": False, "ende": "aus", "frei": True},
                         self._unklar("null"))

    def test_nie_ein_an_false(self):
        """Antwortet das Gerät bis zum Schluss nur mit {an: true}, bleibt „nicht bestätigt“ stehen."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe(); a.loslassen(); await ruhe();
          for (let i = 1; i < 40 && halteAktiv(); i++) { anfragen[i]?.ja({ an: true }); await lauf(400); }
          zeigen({ ende: letzter().phase, je_aus: phasen().includes("aus"), frei: !halteAktiv() });""")
        self.assertEqual({"ende": "unbestaetigt", "je_aus": False, "frei": True}, r)

    def test_aus_ohne_antwort(self):
        """Kommt gar nichts zurück, wartet die Taste nicht ewig: nach 1,5 s „nicht bestätigt“ und der nächste Versuch."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe(); a.loslassen(); await lauf(1400);
          const vorher = letzter().phase; await lauf(500); const nachher = letzter().phase, versuche = raus(); await lauf(20000);
          zeigen({ vorher, nachher, versuche, ende: letzter(), frei: !halteAktiv(), viele: raus().length > 3 });""")
        self.assertEqual("endet", r["vorher"])
        self.assertEqual("unbestaetigt", r["nachher"])
        self.assertEqual(["AN", "AUS", "AUS"], r["versuche"])
        self.assertEqual("unbestaetigt", r["ende"]["phase"])
        self.assertTrue(r["frei"])
        self.assertTrue(r["viele"])

    def test_spaete_bestaetigung_zaehlt(self):
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe(); a.loslassen(); await lauf(2000);
          const vorher = letzter().phase; anfragen[1].ja({ an: false, rest_ms: 0 }); await ruhe(); zeigen({ vorher, ende: letzter().phase, frei: !halteAktiv() });""")
        self.assertEqual({"vorher": "unbestaetigt", "ende": "aus", "frei": True}, r)

    def test_an_ohne_klare_antwort(self):
        """Ohne an === true steht nie „An“ da; ob es geschaltet hat, ist offen, also AUS hinterher."""
        for antwort in ("null", "{}", "{ rest_ms: 5000 }"):
            r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja(%s); await ruhe(); zeigen({ raus: raus(), je_an: phasen().includes("an") });""" % antwort)
            self.assertEqual({"raus": ["AN", "AUS"], "je_an": False}, r, antwort)

    def test_losgelassen_und_an_bleibt_offen(self):
        """Eine Heizung darf im Service 2 s je Druck laufen (Gesamtplan, Zuordnungsprobe): AUS wartet nicht bis zur Zeitgrenze der AN-Anfrage."""
        r = node("""const a = taste("ssr_kaffee"); a.druecken(); await lauf(200); a.loslassen(); await lauf(600); const vor = raus(); await lauf(200);
          const nach = raus(), ab = !!anfragen[0].abgebrochen; anfragen[1].ja({ an: false, rest_ms: 0 }); await lauf(700); const zweites = raus();
          anfragen[2].ja({ an: false, rest_ms: 0 }); await ruhe(); zeigen({ vor, nach, ab, zweites, frei: !halteAktiv() });""")
        self.assertEqual({"vor": ["AN"], "nach": ["AN", "AUS"], "ab": True, "zweites": ["AN", "AUS", "AUS"], "frei": True}, r)


class SeiteVerdeckt(unittest.TestCase):
    def test_verdeckt_waehrend_an_laeuft(self):
        """Der Browser bricht normale Anfragen ab. AN abbrechen, AUS sofort mit keepalive, nach der Rückkehr noch einmal bis bestätigt."""
        r = node("""const a = taste(); a.druecken(); await ruhe(); a.verlassen(); await ruhe(); const weg = raus(), ab = !!anfragen[0].abgebrochen;
          anfragen[1].nein(0); await lauf(500); const still = raus(); a.zurueck(); await ruhe(); const da = raus();
          anfragen[3]?.ja({ an: false, rest_ms: 0 }); await lauf(1000); anfragen[4]?.ja({ an: false, rest_ms: 0 }); await ruhe();
          zeigen({ weg, ab, still, da, frei: !halteAktiv() });""")
        self.assertEqual(["AN", "AUS!"], r["weg"])
        self.assertTrue(r["ab"])
        self.assertEqual(["AN", "AUS!", "AUS!"], r["still"])   # auch verdeckt weiter senden, solange der Browser es zulässt
        self.assertEqual(["AN", "AUS!", "AUS!", "AUS"], r["da"])
        self.assertTrue(r["frei"])

    def test_verdeckt_waehrend_an(self):
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe(); a.verlassen(); await ruhe(); const weg = raus();
          anfragen[1].ja({ an: false, rest_ms: 0 }); await ruhe(); a.zurueck(); await ruhe(); anfragen[2]?.ja({ an: false, rest_ms: 0 }); await ruhe();
          zeigen({ weg, ende: letzter().phase, frei: !halteAktiv() });""")
        self.assertEqual({"weg": ["AN", "AUS!"], "ende": "aus", "frei": True}, r)

    def test_verdeckt_unklare_antwort(self):
        """Auch die Antwort auf das AUS mit keepalive zählt nur mit an === false."""
        for antwort in ("{ an: true }", "null"):
            r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe(); a.verlassen(); await ruhe();
              anfragen[1].ja(%s); await ruhe(); const gesperrt = halteAktiv(), je_aus = phasen().includes("aus"); a.zurueck(); await ruhe();
              anfragen[anfragen.length - 1].ja({ an: false, rest_ms: 0 }); await ruhe(); zeigen({ gesperrt, je_aus, ende: letzter().phase, frei: !halteAktiv() });""" % antwort)
            self.assertEqual({"gesperrt": True, "je_aus": False, "ende": "aus", "frei": True}, r, antwort)

    def test_verdeckt_waehrend_aus(self):
        r = node("""const a = taste(); a.druecken(); await ruhe(); anfragen[0].ja({ an: true, rest_ms: 5000 }); await ruhe(); a.loslassen(); await ruhe(); a.verlassen(); await ruhe();
          zeigen(raus());""")
        self.assertEqual(["AN", "AUS", "AUS!"], r)

    def test_verdeckt_ohne_halten(self):
        r = node("""const a = taste(); a.verlassen(); a.zurueck(); await lauf(1000); zeigen({ raus: raus(), phasen: phasen() });""")
        self.assertEqual({"raus": [], "phasen": []}, r)


if __name__ == "__main__":
    unittest.main()
