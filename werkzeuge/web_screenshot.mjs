#!/usr/bin/env node
// Ganzseitige Screenshots der Web-Oberfläche mit echter Handy-Breite (Chrome über DevTools-Protokoll).
// Chrome kopflos erzwingt sonst mindestens ~500 px Fensterbreite und hängt an offenen SSE-Verbindungen.
//
//   node werkzeuge/web_screenshot.mjs <url> <ausgabe.png> <breite> [hoehe_min] [skalierung] [mobil 0|1] [warten_ms]
//
// Braucht nur Node ≥ 22 (eingebautes WebSocket) und Google Chrome.
import { spawn } from 'node:child_process';
import { writeFileSync, mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

const [url, aus, breiteS, hoeheS = '844', skalS = '2', mobilS = '1', wartenS = '4000'] = process.argv.slice(2);
if (!url || !aus || !breiteS) {
  console.error('Aufruf: web_screenshot.mjs <url> <ausgabe.png> <breite> [hoehe_min] [skalierung] [mobil] [warten_ms]');
  process.exit(2);
}
const breite = +breiteS, hoeheMin = +hoeheS, skal = +skalS, mobil = mobilS === '1', warten = +wartenS;
const CHROME = '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const PORT = 9300 + Math.floor(Math.random() * 600);
const profil = mkdtempSync(join(process.env.TMPDIR || tmpdir(), 'r58_chrome_'));
const chrome = spawn(CHROME, ['--headless=new', '--use-mock-keychain', '--disable-gpu', '--hide-scrollbars', `--remote-debugging-port=${PORT}`,
  `--user-data-dir=${profil}`, '--no-first-run', '--no-default-browser-check', 'about:blank'], { stdio: 'ignore' });
const schlaf = ms => new Promise(r => setTimeout(r, ms));

async function ziel() {
  for (let i = 0; i < 50; i++) {
    try {
      const l = await (await fetch(`http://127.0.0.1:${PORT}/json/list`)).json();
      const p = l.find(t => t.type === 'page');
      if (p) return p.webSocketDebuggerUrl;
    } catch { /* Chrome startet noch */ }
    await schlaf(200);
  }
  throw new Error('Chrome antwortet nicht');
}

let fertig = false;
try {
  const ws = new WebSocket(await ziel());
  await new Promise((ok, f) => { ws.onopen = ok; ws.onerror = f; });
  let id = 0;
  const offen = new Map();
  ws.onmessage = e => {
    const m = JSON.parse(e.data);
    if (m.id && offen.has(m.id)) { const { ok, f } = offen.get(m.id); offen.delete(m.id); m.error ? f(new Error(JSON.stringify(m.error))) : ok(m.result); }
  };
  const cdp = (method, params = {}) => new Promise((ok, f) => { const i = ++id; offen.set(i, { ok, f }); ws.send(JSON.stringify({ id: i, method, params })); });
  const metrik = h => cdp('Emulation.setDeviceMetricsOverride', { width: breite, height: h, deviceScaleFactor: skal, mobile: mobil });
  await cdp('Page.enable');
  await metrik(hoeheMin);
  if (mobil) await cdp('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
  await cdp('Page.navigate', { url });
  await schlaf(warten);
  const hoehe = await cdp('Runtime.evaluate', { expression: 'Math.max(document.documentElement.scrollHeight, document.body.scrollHeight)', returnByValue: true });
  const h = Math.min(Math.max(hoeheMin, Math.ceil(hoehe.result.value)), 8000);
  await metrik(h);
  await schlaf(600);
  const bild = await cdp('Page.captureScreenshot', { format: 'png', captureBeyondViewport: false });
  writeFileSync(aus, Buffer.from(bild.data, 'base64'));
  console.log(`${aus} ${breite}×${h} @${skal}x`);
  ws.close();
  fertig = true;
} catch (e) {
  console.error('Fehler:', e.message);
} finally {
  chrome.kill('SIGTERM');
  await schlaf(300);
  rmSync(profil, { recursive: true, force: true });
  process.exit(fertig ? 0 : 1);
}
