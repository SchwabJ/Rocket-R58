"""Wartung in der App jederzeit erledigen (Einstellungen › Erinnerungen), im kopflosen Chrome gegen den Simulator.

„Erledigt, obwohl nicht fällig“: Knopf, Rückfrage (Abbrechen ändert nichts), Bestätigen setzt den Zähler zurück.
Ohne Node oder Google Chrome wird übersprungen.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import unittest
import urllib.request

from hilfe import SIM

CHROME = os.environ.get("CHROME", "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome")

# Chrome über das DevTools-Protokoll (wie werkzeuge/web_screenshot.mjs); beendet nur den selbst gestarteten Prozess
TREIBER = r"""
import { spawn } from 'node:child_process';
const [chromePfad, basis, profil, port] = process.argv.slice(1);
const chrome = spawn(chromePfad, ['--headless=new', '--use-mock-keychain', '--disable-gpu', `--remote-debugging-port=${port}`,
  `--user-data-dir=${profil}`, '--no-first-run', '--no-default-browser-check', 'about:blank'], { stdio: 'ignore' });
const schlaf = ms => new Promise(r => setTimeout(r, ms));
const bis = async (f, was) => { for (let i = 0; i < 200; i++) { try { const v = await f(); if (v) return v; } catch { /* noch nicht */ } await schlaf(150); } throw new Error('Zeit abgelaufen: ' + was); };
let code = 1;
try {
  const url = await bis(async () => (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()).find(t => t.type === 'page')?.webSocketDebuggerUrl, 'Chrome');
  const ws = new WebSocket(url);
  await new Promise((ok, f) => { ws.onopen = ok; ws.onerror = f; });
  let id = 0; const offen = new Map();
  ws.onmessage = e => { const m = JSON.parse(e.data); offen.get(m.id)?.(m); };
  const cdp = (method, params = {}) => new Promise(ok => { const i = ++id; offen.set(i, ok); ws.send(JSON.stringify({ id: i, method, params })); });
  const js = async expression => (await cdp('Runtime.evaluate', { expression, returnByValue: true })).result?.result?.value;
  const api = async () => Object.fromEntries((await (await fetch(basis + '/api/v1/wartung')).json()).wartungen.map(w => [w.art, w]));
  await cdp('Emulation.setDeviceMetricsOverride', { width: 390, height: 844, deviceScaleFactor: 1, mobile: true });
  await cdp('Page.navigate', { url: basis + '/#/erinnerungen' });
  const aus = {};
  for (const art of ['rueckspuelen', 'filter', 'entkalken']) {
    const knopf = `document.querySelector('#inhalt [data-erledigt="${art}"]')`;
    await bis(() => js(`!!${knopf}`), 'Knopf „Erledigt“ für ' + art);
    const vorher = (await api())[art];
    await js(`${knopf}.click()`);
    await bis(() => js(`!!document.querySelector('.blatt [data-b="ja"]')`), 'Rückfrage ' + art);
    const frage = await js(`document.querySelector('.blatt').textContent.replace(/\\s+/g, ' ').trim()`);
    await js(`document.querySelector('.blatt [data-b="zu"]').click()`);
    await schlaf(600);
    const abgebrochen = (await api())[art];
    await js(`${knopf}.click()`);
    await bis(() => js(`!!document.querySelector('.blatt [data-b="ja"]')`), 'Rückfrage ' + art);
    await js(`document.querySelector('.blatt [data-b="ja"]').click()`);
    const nachher = await bis(async () => { const w = (await api())[art]; return w.letzte_ms > vorher.letzte_ms && w; }, 'Zähler zurück ' + art);
    const seite = `${knopf}.closest('.zeile').querySelector('.titel').textContent`;
    await bis(async () => (await js(seite)) === (art === 'rueckspuelen' ? 'Seither kein Bezug' : 'Heute'), 'Anzeige ' + art);
    aus[art] = { vorher, abgebrochen, nachher, frage };
  }
  console.log(JSON.stringify(aus));
  code = 0;
} catch (e) {
  console.error(e.message);
} finally {
  chrome.kill('SIGTERM');
  await schlaf(400);
  process.exit(code);
}
"""


# Regeln setzen, „Erinnerungen“ öffnen und den Text der Seite holen
TEXT = r"""
import { spawn } from 'node:child_process';
const [chromePfad, basis, profil, port, regeln, erwarte] = process.argv.slice(1);
const chrome = spawn(chromePfad, ['--headless=new', '--use-mock-keychain', '--disable-gpu', `--remote-debugging-port=${port}`,
  `--user-data-dir=${profil}`, '--no-first-run', '--no-default-browser-check', 'about:blank'], { stdio: 'ignore' });
const schlaf = ms => new Promise(r => setTimeout(r, ms));
const bis = async (f, was) => { for (let i = 0; i < 200; i++) { try { const v = await f(); if (v) return v; } catch { /* noch nicht */ } await schlaf(150); } throw new Error('Zeit abgelaufen: ' + was); };
let code = 1;
try {
  const url = await bis(async () => (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()).find(t => t.type === 'page')?.webSocketDebuggerUrl, 'Chrome');
  const ws = new WebSocket(url);
  await new Promise((ok, f) => { ws.onopen = ok; ws.onerror = f; });
  let id = 0; const offen = new Map();
  ws.onmessage = e => { const m = JSON.parse(e.data); offen.get(m.id)?.(m); };
  const cdp = (method, params = {}) => new Promise(ok => { const i = ++id; offen.set(i, ok); ws.send(JSON.stringify({ id: i, method, params })); });
  const js = async expression => (await cdp('Runtime.evaluate', { expression, returnByValue: true })).result?.result?.value;
  await cdp('Emulation.setDeviceMetricsOverride', { width: 390, height: 844, deviceScaleFactor: 1, mobile: true });
  await fetch(basis + '/api/v1/regeln', { method: 'PUT', headers: { 'Content-Type': 'application/json' }, body: regeln });
  await cdp('Page.navigate', { url: basis + '/#/erinnerungen' });
  // Erst alle erwarteten Texte abwarten: Der verkürzte Abstand steht erst mit der Antwort von /api/v1/wartung in der Seite
  const text = await bis(async () => {
    const t = (await js(`document.querySelector('#inhalt')?.textContent || ''`)).replace(/\s+/g, ' ').trim();
    return JSON.parse(erwarte).every(w => t.includes(w)) ? t : null;
  }, `erwarteter Text: ${erwarte}`);
  console.log(JSON.stringify({ text }));
  code = 0;
} catch (e) {
  console.error(e.message);
} finally {
  chrome.kill('SIGTERM');
  await schlaf(400);
  process.exit(code);
}
"""


def freier_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


@unittest.skipUnless(shutil.which("node") and os.path.exists(CHROME), "Node oder Google Chrome fehlt")
class Erinnerungen(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        port = freier_port()
        self.basis = f"http://127.0.0.1:{port}"
        sim = subprocess.Popen([sys.executable, "-B", str(SIM / "sim.py"), "--demo", "--stufe", "3", "--an", "--port", str(port),
                                "--link-port", str(freier_port()), "--einstellungen", f"{self.tmp.name}/einst.json"],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.addCleanup(sim.wait, 10)
        self.addCleanup(sim.terminate)
        for _ in range(150):
            try:
                urllib.request.urlopen(self.basis + "/api/v1/zustand", timeout=2).close()
                return
            except OSError:
                time.sleep(0.2)
        self.fail("Simulator startet nicht")

    def seite(self, regeln, erwarte):
        r = subprocess.run(["node", "--input-type=module", "-e", TEXT, "--", CHROME, self.basis, f"{self.tmp.name}/chrome",
                            str(freier_port()), json.dumps(regeln), json.dumps(erwarte)], capture_output=True, text=True, timeout=90)
        self.assertEqual(0, r.returncode, r.stderr)
        return json.loads(r.stdout)["text"]

    def test_wasserhaerte_verkuerzt_den_abstand(self):
        text = self.seite({"wartung.entkalken_monate": 12, "wartung.haerte_dh": 20},
                          ["Wasserhärte", "Vor ", "Wegen der Wasserhärte alle 6 Monate"])
        self.assertIn("20 °dH", text)
        self.assertIn("Wegen der Wasserhärte alle 6 Monate", text)

    def test_wasserhaerte_null_ist_nicht_gesetzt(self):
        text = self.seite({"wartung.entkalken_monate": 12, "wartung.haerte_dh": 0},
                          ["Wasserhärte nicht gesetzt", "Vor "])
        self.assertIn("Wasserhärte nicht gesetzt", text)
        self.assertNotIn("Wegen der Wasserhärte", text)

    def test_erledigt_obwohl_nicht_faellig(self):
        # Intervalle ab Werk nicht gesetzt: weit oben festlegen, sicher nicht fällig, auch mit den Bezügen aus dem Vorlauf
        urllib.request.urlopen(urllib.request.Request(self.basis + "/api/v1/regeln", method="PUT", headers={"Content-Type": "application/json"},
                               data=json.dumps({"wartung.rueckspuelen_bezuege": 500, "wartung.filter_monate": 6, "wartung.entkalken_monate": 12}).encode()), timeout=10).close()
        r = subprocess.run(["node", "--input-type=module", "-e", TREIBER, "--", CHROME, self.basis, f"{self.tmp.name}/chrome", str(freier_port())],
                           capture_output=True, text=True, timeout=90)
        self.assertEqual(0, r.returncode, r.stderr)
        aus = json.loads(r.stdout)
        for art, x in aus.items():
            with self.subTest(art=art):
                self.assertIs(False, x["vorher"]["faellig"])
                self.assertEqual(x["vorher"]["letzte_ms"], x["abgebrochen"]["letzte_ms"], "Abbrechen hat erledigt")
                self.assertEqual(0, x["nachher"]["seit"])
                self.assertIn("Als erledigt markieren", x["frage"])
        self.assertGreater(aus["rueckspuelen"]["vorher"]["seit"], 0, "kein Bezug im Vorlauf, Zurücksetzen nicht prüfbar")


if __name__ == "__main__":
    unittest.main()
