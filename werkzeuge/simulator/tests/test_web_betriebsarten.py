"""Die App zeigt je Betriebsart nur, was es dort gibt (Originalplatine mit Original- oder eigener Software, Ersatzplatine),
und ohne Sendefreigabe nichts, was als Befehl an die Maschine ginge. Statisch aus firmware/n/web gelesen."""
import json
import pathlib
import re
import shutil
import subprocess
import unittest

import hilfe  # noqa: F401 (Suchpfad zum Simulator)
from kern import regel_ganzzahl

WURZEL = pathlib.Path(__file__).resolve().parents[3]
from web_quelle import ohne_t

WEB = WURZEL / "firmware/n/web"
VERTRAG = json.loads((WURZEL / "protokoll/erzeugt/protokoll.json").read_text(encoding="utf-8"))
REGELN = [r["id"] for r in VERTRAG["regeln"]]


def seite(name):
    return ohne_t((WEB / "seiten" / f"{name}.js").read_text(encoding="utf-8"))


def filter_aus(name):
    """Filter der Seite „Alle Regeln“ (const NUR_… = /…/;), auf die Regeln des Vertrags angewandt."""
    m = re.search(rf"const {name} = /(.+)/;", seite("regeln"))
    return {r for r in REGELN if re.search(m.group(1), r)}


def ausschnitt(quelle, ab, bis="\n}\n"):
    """Eine Funktion oder Konstante aus einer Webdatei (die Module selbst brauchen einen Browser)."""
    i = quelle.index(ab)
    return quelle[i:quelle.index(bis, i) + len(bis)]


def node(code):
    r = subprocess.run(["node", "-e", code], capture_output=True, text=True)
    if r.returncode:
        raise AssertionError(r.stderr)
    return json.loads(r.stdout)


class AlleRegeln(unittest.TestCase):
    def test_nur_ersatzplatine(self):
        weg = filter_aus("NUR_ERSATZ")
        self.assertEqual({r for r in weg if r.startswith("mini.")}, {"mini.protokoll", "mini.baud", "mini.mitschnitt"})
        for gruppe in ("licht.", "summer."):
            self.assertEqual({r for r in REGELN if r.startswith(gruppe)}, {r for r in weg if r.startswith(gruppe)}, gruppe)
        self.assertEqual({r for r in REGELN if r.endswith("_liter")}, {r for r in weg if r.endswith("_liter")})
        # Was es überall gibt, bleibt
        for r in ("shot.ziel_von_s", "shot.ziel_bis_s", "shot.warn_ab_s", "shot.dosis_doppelt_g", "leerlauf.standby_nach_min",
                  "web.aussehen", "platine.software", "energie.preis_ct_kwh"):
            self.assertIn(r, REGELN)
            self.assertNotIn(r, weg)

    def test_nur_regelrechner(self):
        # Das Ende nach Gewicht oder Zeit beherrscht jede Platine mit eigener Software (Seite „Waage“), die Originalsoftware nicht
        ende = {"shot.ausbeute_g", "shot.ende_art", "shot.ende_s", "shot.ende_ab", "shot.ende_notgrenze_s", "shot.ende_lernen", "waage.aus_nach_min", "waage.akku_warnung",
                "shot.empfehlung", "shot.empfehlung_dosis_prozent", "shot.empfehlung_zeit_prozent"}
        self.assertEqual({r for r in REGELN if r.startswith("diagnose.")} | ende, filter_aus("NUR_REGEL"))

    def test_ohne_freigabe(self):
        self.assertEqual({r for r in REGELN if r.startswith("leerlauf.")}, filter_aus("NUR_SENDEN"))

    def test_filter_wird_angewandt(self):
        q = seite("regeln")
        self.assertIn("(ersatzDa() || !NUR_ERSATZ.test(r.id))", q)
        self.assertIn("(regelDa() || !NUR_REGEL.test(r.id))", q)
        self.assertIn("(darfSenden() || !NUR_SENDEN.test(r.id))", q)

    def test_jede_gruppe_hat_einen_namen(self):
        block = re.search(r"const GRUPPEN = \{(.*?)\};", seite("regeln"), re.S).group(1)
        namen = set(re.findall(r"(\w+): \"", block))
        self.assertEqual(set(), {r.split(".")[0] for r in REGELN} - namen)


class OhneFreigabe(unittest.TestCase):
    def test_quelle(self):
        app = ohne_t((WEB / "app.js").read_text(encoding="utf-8"))
        self.assertIn("export const darfSenden = () => S.zustand?.verbindung?.senden !== false;", app)

    def test_seiten_fragen_die_freigabe(self):
        """Jede Seite mit Befehlen an die Maschine fragt darfSenden."""
        for name in ("maschine", "temperaturen", "zeitplan", "system", "regeln", "einstellungen"):
            q = seite(name)
            self.assertRegex(q, r"import \{[^}]*\bdarfSenden\b[^}]*\} from \"\.\./app\.js\"", name)
            self.assertGreaterEqual(len(re.findall(r"darfSenden\(\)", q)), 1, name)
        self.assertIn("if (!darfSenden()) return nurAnzeige();", seite("maschine"))

    @unittest.skipUnless(shutil.which("node"), "node fehlt")
    def test_abgelehnter_befehl_in_klartext(self):
        """Der Grund steht in ganzen Sätzen da; Unbekanntes wird nicht durchgereicht."""
        app = ohne_t((WEB / "app.js").read_text(encoding="utf-8"))
        code = ("const S={adef:{ein:{},sperre:{intern:true}}}, absichtName=()=>'Einschalten'; let senden=true; const darfSenden=()=>senden;"
                + ausschnitt(app, "const GRUND_SATZ =", "\n") + ausschnitt(app, "function ablehnung(")
                + "const e=(t,s=409)=>({status:s,daten:{fehler:t}});"
                  "const a=[ablehnung('ein',e('',0)),ablehnung('ein',e('gesperrt')),ablehnung('ein',e('Sicherer Modus: ESP ist 3-mal')),"
                  "ablehnung('ein',e('Zustand 0x31 passt nicht'))]; senden=false;"
                  "console.log(JSON.stringify([...a,ablehnung('ein',e('gesperrt')),ablehnung('sperre',e('gesperrt'))]))")
        self.assertEqual(["Keine Verbindung zum Gerät.", "Die Bedienung ist gesperrt.", "Sicherer Modus: Bedienen nur am Display.",
                          "Einschalten geht gerade nicht.", "Der ESP darf der Maschine noch nichts senden.", "Die Bedienung ist gesperrt."],
                         node(code))

    def test_vorbruehwerte_waehrend_eines_bezugs(self):
        """202 mit nach_bezug: kein Fehler, die App meldet „Gilt nach dem Bezug“ und zeigt den gewünschten Wert, bis er ankommt."""
        q = ohne_t((WEB / "regel.js").read_text(encoding="utf-8"))
        self.assertIn('toast("Gilt nach dem Bezug")', q)
        code = (ausschnitt(q, "export function nachBezugAnwenden").replace("export ", "")
                + "const offen = new Map([['a', { wert: 5, ruhe: null }]]), aus = [];"
                  "for (const [alt, laeuft, t] of [[2, true, 0], [2, false, 1000], [2, false, 8000], [5, false, 8500]]) {"
                  "const m = nachBezugAnwenden({ a: { wert: alt } }, offen, laeuft, t); aus.push([m.a.wert, offen.size]); }"
                  "console.log(JSON.stringify(aus))")
        self.assertEqual([[5, 1], [5, 1], [5, 1], [5, 0]], node(code))

    def test_einstellungen_des_regelrechners(self):
        """Ohne Senden sind sie weder zu lesen noch zu ändern: Seiten nur daraus zeigen „Nur Anzeige“, ihre Links fehlen."""
        for name in ("regel_einst", "sicherheit", "sichern"):
            self.assertRegex(seite(name), r"regelSeite\([\s\S]*\{ senden: true \}\)", name)
        regel = ohne_t((WEB / "regel.js").read_text(encoding="utf-8"))
        self.assertIn("const da = () => platine() && (!senden || darfSenden());", regel)
        self.assertIn("setHTML(el, platine() ? nurAnzeige() : fehltHier(platine))", regel)
        self.assertIn('da && darfSenden() && link("#/wasser"', seite("einstellungen"))
        self.assertIn('da && darfSenden() && link("#/sichern-handbuch"', seite("einstellungen"))
        self.assertIn('darf && link("#/sicherheit"', seite("gruppe"))
        self.assertIn('if (!regelDa() || !darfSenden()) return "";', seite("temperaturen"))
        self.assertIn('darfSenden() ? werte(k) + (ersatzDa() ? abstimmung(k, titel) : gelernt(k)) : ""', seite("regler"))

    def test_quittieren_nur_mit_freigabe(self):
        for name, q in (("regel.js", ohne_t((WEB / "regel.js").read_text(encoding="utf-8"))), ("service.js", seite("service"))):
            for z in q.splitlines():
                if re.search(r"<button[^>]*data-(r-)?quittieren=", z):
                    self.assertIn("darfSenden()", z, name)

    def test_leisten_rollen_nicht(self):
        """Umschalter mit vielen Einträgen: Journal bricht um, Rohdaten rücken zusammen. Vorher war der letzte Eintrag abgeschnitten."""
        css = ohne_t((WEB / "app.css").read_text(encoding="utf-8"))
        self.assertRegex(css, r"\.segment\.umbruch \{[^}]*flex-wrap: wrap")
        self.assertRegex(css, r"\.segment\.eng button \{[^}]*padding: 0 6px")
        self.assertIn("segment umbruch", seite("technik"))
        self.assertIn("segment eng", seite("analyse"))

    def test_grund_der_matter_schalter_bricht_um(self):
        """Ohne Freigabe steht dort ein ganzer Satz; ohne Umbruch war die Seite breiter als das iPhone (422 statt 375)."""
        self.assertRegex(seite("technik"), r"\.mt-befehl\.grund \{[^}]*white-space: normal")
        self.assertIn('<span class="mt-befehl grund">', seite("technik"))

    def test_uhr_stellen_nur_mit_weg(self):
        self.assertIn("darfSenden() && S.adef.uhr_stellen?.weg_vollstaendig === true", seite("system"))


class Datenquellen(unittest.TestCase):
    def test_uhr_nur_mit_originalsoftware(self):
        self.assertIn('if (u == null) return "";', seite("system"))

    def test_gesamtstrom_nur_ersatzplatine(self):
        self.assertIn('ersatzDa() ? leseZeile("Gesamtstrom"', seite("regler"))

    def test_rohdaten_nur_mit_originalsoftware(self):
        """Das Display-Protokoll spricht nur die Originalsoftware: mit Regelrechner weder Seite noch Verweis noch Zähler."""
        self.assertIn('!regelDa() && link("#/analyse"', seite("gruppe"))
        self.assertIn('da ? "Werte, alle Regeln, Admin"', seite("gruppe"))
        q = seite("analyse")
        self.assertIn("if (regelDa()) {", ausschnitt(q, "async function abgleich()", "\n  }\n"))
        self.assertIn("zustand() { if (el) abgleich(); }", q)
        self.assertIn("if (regelDa()) return leitungRegel();", ausschnitt(seite("technik"), "function leitung()", "\n  }\n"))
        self.assertNotIn("Maschine → Display", ausschnitt(seite("technik"), "function leitungRegel()", "\n  }\n"))

    def test_abschaltgrenzen_erklaert_hinter_i(self):
        self.assertRegex(seite("sicherheit"), r'kopfInfo\("Abschaltgrenzen der Kessel", "[^"]*nie über den festen Wert')
        self.assertNotIn('class="liste-wert"', seite("sicherheit"))

    def test_ursachen_in_klartext(self):
        """Jede Reset-Ursache aus n_diag.c hat einen Text, sonst stünde ihr Codewort auf der Seite."""
        c = (WURZEL / "firmware/n/components/n_kern/src/n_diag.c").read_text(encoding="utf-8")
        namen = re.findall(r'"(\w+)"', re.search(r"URSACHE_NAME\[6\] = \{(.*?)\};", c, re.S).group(1))
        self.assertEqual(6, len(namen))
        text = dict(re.findall(r'(\w+): "([^"]+)"', re.search(r"const URSACHE = \{(.*?)\};", seite("diagnose")).group(1)))
        self.assertEqual(set(namen), set(text))
        self.assertFalse([t for t in text.values() if "_" in t])

    @unittest.skipUnless(shutil.which("node"), "node fehlt")
    def test_tagesschnitt_ab_dem_ersten_tag(self):
        """Tage vor dem ersten Betrieb zählen nicht in den Schnitt (jüngster Tag steht vorn)."""
        leer = {"laufzeit_min": 0, "bezuege": 0}
        faelle = [[], [leer, leer], [{"bezuege": 2}, leer, leer], [leer, {"bezuege": 1}, leer], [leer, {"laufzeit_min": 5}, {"spuelen": 1}, leer]]
        q = ohne_t((WEB / "diagramm.js").read_text(encoding="utf-8"))
        code = (ausschnitt(q, "function seitBeginn(") + ausschnitt(q, "const schnittText =", "\n")
                + f"console.log(JSON.stringify([{json.dumps(faelle)}.map(x=>seitBeginn(x).length),[1,3].map(schnittText)]))")
        self.assertEqual([[0, 0, 1, 2, 3], ["seit heute", "Schnitt der letzten 3 Tage"]], node(code))

    def test_lade_text_vor_leer_text(self):
        """Solange nichts geladen ist, steht „Lädt …“ da, nicht „noch keine …“."""
        for name in ("heizung", "logbuch", "rezepte"):
            self.assertIn("Lädt …", seite(name), name)


class AnCn4(unittest.TestCase):
    """Trägerplatine an CN4: Das Display hängt an der Originalplatine. Was nur ein Display am ESP betrifft, fehlt; nichts nennt es getrennt."""
    def test_quelle(self):
        app = ohne_t((WEB / "app.js").read_text(encoding="utf-8"))
        self.assertIn('export const ohneDisplay = () => S.system?.leitung?.bruecke?.betrieb === "cn4";', app)
        for name in ("technik", "maschine", "regeln", "system", "gruppe", "einstellungen", "einst"):
            self.assertRegex(seite(name), r"import \{[^}]*\bohneDisplay\b[^}]*\} from \"\.\./app\.js\"", name)

    def test_kein_getrenntes_display(self):
        q = ausschnitt(seite("technik"), "function geraete()", "\n  }\n")
        self.assertIn("ohneDisplay() ? \"\" :", q)
        self.assertLess(q.index("ohneDisplay()"), q.index("nicht verbunden"))

    def test_einstellungen_des_displays(self):
        # Ohne Display fehlt „Großes Display“ unter „Geräte“
        # Ab Software 1.9 stellt der ESP Helligkeit und Status-LED der Hauptplatine: dann gibt es „Display“ auch ohne eigenes
        self.assertIn('(!ohneDisplay() || lichtDa()) && "Displays"', seite("einstellungen"))
        self.assertIn('(!ohneDisplay() || lichtDa()) && link("#/anzeige"', seite("gruppe"))
        # Die Status-LED ist ein eigenes Gerät, nicht Teil des großen Displays
        self.assertIn('lichtDa() && S.rdef["led.an"] && link("#/status-led"', seite("gruppe"))
        self.assertNotIn("statusLed(r)", ausschnitt(seite("einst"), "function anzeige(r)", "const ohneKopf"))
        self.assertIn('"status-led": statusLed', seite("einst"))
        self.assertIn('ohneDisplay() ? "" : ` · Display ${name("anzeige.aussehen")}`', seite("einstellungen"))
        self.assertIn('ohneDisplay() ? "" : aussehenWahl(r, "anzeige.aussehen"', seite("einst"))
        self.assertIn("if (!p || !regeln || ohneDisplay()) return \"\";", seite("system"))
        self.assertIn("S.system?.leitung?.platine && !ohneDisplay() && \"Platine\"", seite("gruppe"))
        # „Alle Regeln“: nur was ein Display am ESP braucht, fehlt. Die Dauer der Shot-Anzeige gilt auch für die App
        self.assertIn("(!ohneDisplay() || !NUR_DISPLAY.test(r.id) || lichtDa() && LICHT_HELL.test(r.id) || schonerDa() && r.id === \"anzeige.schoner_min\")", seite("regeln"))
        # Abdunkeln: ab Software 1.21 auch auf der Originalplatine
        self.assertIn('ohneDisplay() && !schonerDa() ? "" : regelZeile(r, "anzeige.schoner_min"', seite("einst"))
        self.assertIn("(lichtDa() || !NUR_LICHT.test(r.id))", seite("regeln"))
        self.assertEqual({r for r in REGELN if r.startswith("led.")} | {"anzeige.helligkeit_standby"}, filter_aus("NUR_LICHT"))
        self.assertEqual({r for r in REGELN if r.startswith(("anzeige.helligkeit_", "anzeige.nacht_"))}, filter_aus("LICHT_HELL"))
        self.assertEqual({r for r in REGELN if r.startswith("anzeige.")} - {"anzeige.bezug_rueckkehr_s"} | {"platine.software"},
                         filter_aus("NUR_DISPLAY"))

    def test_lecksensor_an_der_originalplatine(self):
        """Ab Hauptplatine 1.21 unter „Wasser“, nur bei Festwasser. Unbekannte Einstellungen blendet einstFehlt aus."""
        q = seite("regel_einst")
        w = ausschnitt(q, "function wasser()", "function spuelen()")
        self.assertIn('${ersatzDa() || EINST.map.wasserquelle?.wert === 1 ? "" : ', w)
        self.assertIn('["leck_an"]', w)
        self.assertIn("Trocken und nicht angeschlossen sehen für die Maschine gleich aus", w)
        r = (WEB / "regel.js").read_text(encoding="utf-8")
        self.assertIn('name === "leck_an" && originalDa() ? "wasser" : SEITE_VON[name]', r)

    def test_richtiger_stecker(self):
        self.assertIn('ohneDisplay() ? "Er gehört an CN4 der Hauptplatine."', seite("maschine"))


class Ersatzplatine(unittest.TestCase):
    def test_werte_nur_mit_fuehler(self):
        """Druck, Gewicht und Tara stehen erst da, wenn der Sensor eingerichtet ist."""
        q = seite("regel_einst")
        self.assertIn("filter(i => r?.druck_mbar?.[i] != null)", q)
        self.assertIn('!waage ? "" : lese("Gewicht"', q)
        self.assertIn('waage ? knopfZeile("Tara"', q)
        self.assertIn("if (x.waage_roh != null) z.push", seite("service"))

    def test_anschluesse_ohne_textwand(self):
        """Die Einstellungen eines Steckers stehen in einem Blatt (eine Zeile je Einstellung), nicht als Links im Fließtext."""
        q = seite("anschluesse")
        self.assertNotIn("Einstellungen: ", q)
        self.assertRegex(q, r'data-einst-blatt="\$\{esc\(id\)\}" role="button" tabindex="0"')
        self.assertIn('<a class="zeile tipp" data-b="zu"', q)

    def test_erklaerung_des_handbuchs_hinter_i(self):
        q = seite("handbuch")
        self.assertRegex(q, r'export const info = "Das Handbuch erklärt')
        self.assertEqual(1, q.count("Das Handbuch erklärt"))

    @unittest.skipUnless(shutil.which("node"), "node fehlt")
    def test_rueckweg_im_handbuch(self):
        q = seite("handbuch")
        code = ("const location={hash:''}, originalDa=()=>false;" + ausschnitt(q, "const ABSCHNITTE =", ";\n") + ausschnitt(q, "const ORIGINAL =", ";")
                + ausschnitt(q, "const abschnitte =", ";\n") + ausschnitt(q, "const VON_PRAEFIX =", ";\n")
                + ausschnitt(q, "const abschnittVon =", "\n") + ausschnitt(q, "function stelle(") + ausschnitt(q, "function zurueck(")
                + "console.log(JSON.stringify(['', '?s=fehler', '?e=fehler-F05', '?s=platine', '?e=platine', '?s=<b>']"
                  ".map(x => { location.hash = '#/handbuch' + x; const z = zurueck(); return z && [z.href, z.titel]; })))")
        ueber = ["#/handbuch", "Handbuch"]
        self.assertEqual([None, ueber, ["#/handbuch?s=fehler", "Fehler"], ueber, ueber, None], node(code))
        self.assertIn("mod.zurueck?.() || zurueckVon(", ohne_t((WEB / "app.js").read_text(encoding="utf-8")))

    def test_links_zeigen_einen_pfeil(self):
        """Eine Zeile, die auf eine andere Seite führt, trägt rechts den Pfeil."""
        for d in sorted((WEB / "seiten").glob("*.js")):
            q = ohne_t(d.read_text(encoding="utf-8"))
            for m in re.finditer(r'<a class="zeile tipp[^>]*>', q):
                ende = q.find("</a>", m.end())
                self.assertIn("I.chev", q[m.end():ende], f"{d.name}: {q[m.start():m.start() + 90]}")


class Sprache(unittest.TestCase):
    def test_kein_n_als_name_in_texten(self):
        """„N“ ist der Name im Code; auf der Seite heißt er „der ESP“."""
        for d in sorted([*WEB.glob("*.js"), *(WEB / "seiten").glob("*.js")]):
            q = re.sub(r"/\*.*?\*/", "", d.read_text(encoding="utf-8"), flags=re.S)
            for z in q.splitlines():
                z = re.sub(r"(^|\s)//.*$", "", z)
                for t in re.findall(r"\"[^\"]*\"|>[^<>]*<", z):
                    self.assertIsNone(re.search(r"(^|[ „(>\"])N( [a-zäöü]|[<\"])", t), f"{d.name}: {t[:120]}")

    @unittest.skipUnless(shutil.which("node"), "node fehlt")
    def test_zahl_und_einheit_bleiben_zusammen(self):
        ui = ohne_t((WEB / "ui.js").read_text(encoding="utf-8"))
        code = ("const gradText = s => s, kernText = s => s;\n" + ausschnitt(ui, "const festeEinheit =", "\n")
                + "console.log(JSON.stringify(['1,4 Wh, 0,05 ct', '39,8 g von 36 g', '5 Kessel', '3 min 20 s', null].map(festeEinheit)))")
        self.assertEqual(["1,4\u00a0Wh, 0,05\u00a0ct", "39,8\u00a0g von 36\u00a0g", "5 Kessel", "3\u00a0min 20\u00a0s", ""], node(code))
        self.assertIn("${esc(festeEinheit(satz))}", seite("diagnose"))
        self.assertIn("${esc(messText(w))}", seite("sicherheit"))   # Zahl und Einheit hängen dort zusammen (einheiten.js)
        self.assertNotRegex(seite("service"), r"(Rahmen|Parität|Unterbrechung|Überlauf) \$\{zahl")

    def test_schritt_passt_zur_regel(self):
        """−/+ dürfen nur Werte schicken, die der Kern annimmt: ganze Zahlen (Schritt 0,5 g beim Vorlauf ging nie durch)."""
        block = re.search(r"const SCHRITT = \{(.*?)\};", ohne_t((WEB / "ui.js").read_text(encoding="utf-8")), re.S).group(1)
        schritte = {k: float(v) for k, v in re.findall(r'"([\w.]+)": ([\d.]+)', block)}
        self.assertGreater(len(schritte), 10)
        regeln = {r["id"]: r for r in VERTRAG["regeln"]}
        for k, v in schritte.items():
            self.assertIn(k, regeln)
            self.assertTrue(v.is_integer() or not regel_ganzzahl(regeln[k]), f"{k}: Schritt {v}")

    def test_schalter_statt_null_und_eins(self):
        """„Alle Regeln“: 0 und 1 heißen aus und an."""
        q = seite("regeln")
        self.assertIn("if (jaNein(r)) eingabe = `<select", q)
        self.assertIn('[[0, "aus"], [1, "an"]]', q)

    def test_pegel_deutsch(self):
        for name in ("anschluesse", "einrichtung"):
            self.assertIsNone(re.search(r'"(high|low)"', seite(name)), name)

    def test_minuszeichen(self):
        """Negative Zahlen tragen ein Minuszeichen, keinen Bindestrich (−58 dBm, −5 bis 5 K)."""
        zahl = ausschnitt(ohne_t((WEB / "app.js").read_text(encoding="utf-8")), "export function zahl").replace("export ", "")
        num = ausschnitt(ohne_t((WEB / "regel.js").read_text(encoding="utf-8")), "const num = ", "\n")
        self.assertEqual(["−58", "−0,5", "1.200", "−5", "5"], node(
            f"const locale = () => 'de-DE';\n{zahl}\n{num}\nconsole.log(JSON.stringify([zahl(-58), zahl(-0.5, 1), zahl(1200), num(-5, 0), num(5, 0)]))"))
        self.assertIn("${zahl(sys.n.wlan.rssi)} dBm", seite("technik"))
        for datei in [WEB / "app.js", WEB / "regel.js", *sorted((WEB / "seiten").glob("*.js"))]:
            for zeile in datei.read_text(encoding="utf-8").splitlines():
                if re.search(r"const \w+ = \(v, nk.*toLocaleString", zeile):
                    self.assertIn('.replace("-", "−")', zeile, datei.name)

    def test_ablehnung_des_updates_in_klartext(self):
        """Jede Ablehnung (409) des Regelrechner-Updates hat in der App einen eigenen Satz (sonst stünde dort „erzwingen=true“)."""
        c = (WURZEL / "firmware/n/components/n_kern/src/n_regel_api.c").read_text(encoding="utf-8")
        codes = set(re.findall(r'fehler\(aus, 409, "[^"]*", "(\w+)"\)', c))
        self.assertIn("nicht_standby", codes)
        codes.discard("einrichtung")   # PUT einstellung (Freigabe zum Heizen), keine Ablehnung des Updates
        texte = dict(re.findall(r'(\w+): "([^"]+)"', ausschnitt(ohne_t((WEB / "regel.js").read_text(encoding="utf-8")), "const UPDATE_409 =", "};")))
        self.assertEqual(codes, set(texte))
        self.assertFalse([t for t in texte.values() if "=" in t or "STM32" in t])

    def test_kein_controller_kein_http(self):
        for d in sorted((WEB / "seiten").glob("*.js")):
            q = ohne_t(d.read_text(encoding="utf-8"))
            self.assertIsNone(re.search(r"[>\" ]Controller[ <\".n]", q), d.name)
            self.assertNotIn("`HTTP ${", q, d.name)


if __name__ == "__main__":
    unittest.main()
