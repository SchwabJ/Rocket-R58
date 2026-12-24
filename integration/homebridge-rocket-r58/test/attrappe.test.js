import assert from 'node:assert/strict';
import { afterEach, beforeEach, test } from 'node:test';
import { dummy, sleep, start, until } from './helpers.js';

let d;
let h;
beforeEach(async () => { d = await dummy(); });
afterEach(async () => { h?.stop(); h = undefined; await d.close(); });

const up = async (opts) => {
  h = start(d.address, opts);
  await until(() => h.part('maschine') && h.read('maschine', 'On') !== 'keine Antwort', 'erste Abfrage');
  return h;
};
const intents = () => d.posts.map((p) => p.body.art);

test('Teile und Werte aus dem Zustand, Grenzen aus der API', async () => {
  await up();
  assert.equal(h.read('maschine', 'On'), false);
  assert.equal(h.read('kaffeekessel', 'CurrentTemperature'), 93.5);
  assert.equal(h.read('kaffeekessel', 'TargetTemperature'), 96);
  assert.deepEqual(h.char('kaffeekessel', 'TargetTemperature').props, { minValue: 90, maxValue: 98, minStep: 1 });
  assert.deepEqual(h.char('kaffeekessel', 'TargetHeatingCoolingState').props.validValues, [1]);
  assert.deepEqual(h.char('dampfkessel', 'TargetHeatingCoolingState').props.validValues, [0, 1]);
  assert.equal(h.read('dampfschalter', 'On'), true);
  assert.equal(h.read('bereit', 'ContactSensorState'), 1);
  assert.equal(h.read('stoerung', 'ContactSensorState'), 0);
  assert.equal(h.read('wartung', 'ContactSensorState'), 0);
  assert.equal(h.part('gefahr'), undefined, 'ohne Meldung der Platine nicht angelegt');
  assert.equal(h.part('muehle'), undefined, 'nicht eingerichtet');
  assert.equal(h.api.accessories.size, 7);
});

test('Änderungen: Grenzen, Gefahr, Störung, Bereit, Soll außerhalb', async () => {
  await up();
  d.z.absichten.soll_dampf.bereich = [110, 126];
  d.z.werte['kessel.kaffee.soll'].wert = 88;
  d.z.werte['maschine.gefahr'].wert = false;
  d.z.werte['fehler.nummer'].wert = 4;
  d.z.werte['bereitschaft.phase'].wert = 'bereit';
  await until(() => h.part('gefahr'), 'Gefahr angelegt');
  await until(() => h.read('bereit', 'ContactSensorState') === 0, 'bereit');
  assert.equal(h.char('dampfkessel', 'TargetTemperature').props.minValue, 110);
  assert.equal(h.char('kaffeekessel', 'TargetTemperature').props.minValue, 88);
  assert.equal(h.read('stoerung', 'ContactSensorState'), 1);
  d.z.werte['maschine.gefahr'].wert = true;
  await until(() => h.read('gefahr', 'ContactSensorState') === 1, 'Gefahr offen');
});

test('Belegungssensor und abgeschaltete Teile', async () => {
  await up({ config: { bereitAls: 'belegung', teile: { wartung: false, dampfschalter: false } } });
  assert.equal(h.read('bereit', 'OccupancyDetected'), 0);
  assert.equal(h.part('wartung'), undefined);
  assert.equal(h.api.accessories.size, 5);
});

test('ältere Firmware: fehlende Teile entfallen, auch aus dem Cache', async () => {
  await up();
  const cached = [...h.api.accessories.values()];
  h.stop();
  delete d.z.werte['wartung.faellig'];
  delete d.z.absichten.dampfkessel;
  d.mill = null;
  await up({ api: h.api, cached });
  await until(() => !h.part('wartung') && !h.part('dampfschalter'), 'Teile entfernt');
  assert.deepEqual(h.char('dampfkessel', 'TargetHeatingCoolingState').props.validValues, [1]);
  assert.equal(h.read('maschine', 'On'), false);
});

test('Maschine weg: Keine Antwort, kein Entfernen, danach wieder da', async () => {
  await up();
  d.hook = (req) => { req.socket.destroy(); return true; };
  await until(() => h.read('maschine', 'On') === 'keine Antwort', 'offline');
  assert.equal(h.read('kaffeekessel', 'CurrentTemperature'), 'keine Antwort');
  assert.equal(h.api.accessories.size, 7);
  await assert.rejects(h.set('maschine', 'On', true), /-70402/);
  d.hook = null;
  await until(() => h.read('maschine', 'On') === false, 'wieder da');
  await sleep(300);
  assert.equal(d.posts.length, 0, 'nichts nachgeholt');
});

test('ESP antwortet, Maschine still: Keine Antwort', async () => {
  await up();
  d.z.verbindung.maschine = 'still';
  await until(() => h.read('maschine', 'On') === 'keine Antwort', 'still');
  assert.equal(h.read('bereit', 'ContactSensorState'), 'keine Antwort');
});

test('kaputtes JSON, 500, Weiterleitung und zu große Antwort gelten als weg', async () => {
  await up();
  for (const [what, reply] of [
    ['JSON', (res) => res.end('{kaputt')],
    ['500', (res) => { res.writeHead(500); res.end('Fehler'); }],
    ['Weiterleitung', (res) => { res.writeHead(302, { location: 'http://example.com/' }); res.end(); }],
    ['zu groß', (res) => res.end(`{"x":"${'a'.repeat(200_000)}"}`)],
  ]) {
    d.hook = (_req, res) => { reply(res); return true; };
    await until(() => h.read('maschine', 'On') === 'keine Antwort', what);
    d.hook = null;
    await until(() => h.read('maschine', 'On') === false, `nach ${what}`);
  }
});

test('hängende Verbindung: Zeitlimit, Abstand wächst, nie zwei Anfragen zugleich', async () => {
  await up({ timeoutMs: 100 });
  const times = [];
  d.hook = () => { times.push(Date.now()); return true; };
  await until(() => h.read('maschine', 'On') === 'keine Antwort', 'offline');
  await until(() => times.length >= 4, 'vier Versuche');
  assert.ok(times[3] - times[2] > times[1] - times[0], `Abstände ${times.map((t) => t - times[0])}`);
  assert.equal(d.maxOpen, 1);
  assert.equal(d.headers.at(-1).connection, 'close');
});

test('Befehle: Ein, Soll, Schieberegler zusammengefasst, ohne Origin', async () => {
  await up();
  await h.set('maschine', 'On', true);
  assert.equal(h.read('maschine', 'On'), true, 'Wunsch steht, solange ausstehend');
  await Promise.all([91, 92, 95.4].map((v) => h.set('kaffeekessel', 'TargetTemperature', v)));
  assert.deepEqual(d.posts.map((p) => p.body), [{ art: 'ein' }, { art: 'soll_kaffee', wert: 95 }]);
  assert.ok(d.headers.every((x) => !x.origin));
  d.z.werte['maschine.standby'].wert = false;
  d.z.werte['kessel.kaffee.soll'].wert = 95;
  await sleep(200);
  assert.equal(h.read('maschine', 'On'), true);
});

test('schon im Ziel: nichts senden', async () => {
  await up();
  await h.set('maschine', 'On', false);
  await h.set('dampfschalter', 'On', true);
  await h.set('dampfkessel', 'TargetHeatingCoolingState', 1);
  assert.equal(d.posts.length, 0);
});

test('Dampf aus über Thermostat und Schalter ist dieselbe Absicht', async () => {
  await up();
  await h.set('dampfkessel', 'TargetHeatingCoolingState', 0);
  assert.equal(h.read('dampfschalter', 'On'), false);
  assert.deepEqual(d.posts[0].body, { art: 'dampfkessel', wert: false });
});

for (const status of [403, 409]) {
  test(`Ablehnung ${status}: Fehler in Home, echter Stand zurück, nicht wiederholt`, async () => {
    await up();
    d.hook = (req, _res, send) => req.method === 'POST' && (send(status, { fehler: 'gesperrt', code: 'x' }), true);
    const shown = h.char('maschine', 'On');
    shown.value = true; // HomeKit hat den Wunsch schon angezeigt
    await assert.rejects(h.set('maschine', 'On', true), /-70402/);
    await until(() => shown.value === false && !shown.error, 'zurückgeschrieben');
    assert.equal(h.read('maschine', 'On'), false);
    await sleep(200);
    assert.equal(d.posts.length, 1);
    assert.ok(h.lines.some((l) => l.includes('gesperrt')));
  });
}

test('später gescheitert: wieder der echte Stand', async () => {
  await up();
  await h.set('maschine', 'On', true);
  assert.equal(h.read('maschine', 'On'), true);
  d.z.laufend = [{ id: 1, zustand: 'gescheitert', grund: 'keine Bestätigung' }];
  await until(() => h.read('maschine', 'On') === false, 'zurück');
  assert.equal(d.posts.length, 1);
});

test('„ein“ läuft ins Zeitlimit: genau ein POST', async () => {
  await up({ timeoutMs: 150 });
  d.hook = (req) => req.method === 'POST';
  await assert.rejects(h.set('maschine', 'On', true), /-70402/);
  await sleep(500);
  assert.deepEqual(intents(), ['ein']);
});

test('Antwort später als HomeKit wartet: kein zweiter POST', async () => {
  await up({ timeoutMs: 800, timing: { onSetMs: 100 } });
  d.hook = (req) => req.method === 'POST';
  await h.set('maschine', 'On', true); // HomeKit nicht länger warten lassen
  await until(() => h.lines.some((l) => l.includes('abgelehnt')), 'spätes Scheitern');
  assert.equal(h.read('maschine', 'On'), false);
  assert.deepEqual(intents(), ['ein']);
});

test('Befehl verfällt in der Warteschlange und wird nie gesendet', async () => {
  await up();
  let hanging = false;
  d.hook = (req, _res, send) => {
    if (req.method !== 'GET' || hanging) return false;
    hanging = true;
    setTimeout(() => send(200, d.z), 700);
    return true;
  };
  await until(() => hanging, 'Abfrage hängt');
  await assert.rejects(h.set('maschine', 'On', true), /-70402/);
  await sleep(900);
  assert.equal(d.posts.length, 0);
});

test('Neustart von Homebridge sendet nichts', async () => {
  await up();
  const cached = [...h.api.accessories.values()];
  h.stop();
  await up({ api: h.api, cached });
  await sleep(200);
  assert.equal(d.posts.length, 0);
});

test('Mühle: nur wenn eingerichtet, schalten, unerreichbar, entfernt', async () => {
  d.mill = { eingerichtet: true, erreichbar: true, an: false };
  await up();
  await until(() => h.part('muehle'), 'Mühle');
  await h.set('muehle', 'On', true);
  assert.deepEqual(d.posts[0], { path: '/api/v1/muehle', body: { aktion: 'schalten', an: true } });
  await until(() => h.read('muehle', 'On') === true, 'an');
  d.mill = { eingerichtet: true, erreichbar: false, an: null };
  await until(() => h.read('muehle', 'On') === 'keine Antwort', 'unerreichbar');
  assert.equal(h.read('maschine', 'On'), false);
  d.mill = { eingerichtet: false, erreichbar: false, an: null };
  await until(() => !h.part('muehle'), 'entfernt');
});

test('°F an der Maschine: Thermostate ohne Werte', async () => {
  await up();
  d.z.werte['maschine.einheit'].wert = 'F';
  await until(() => h.read('kaffeekessel', 'TargetTemperature') === 'keine Antwort', 'F');
});

const slowPoll = () => up({ pollMs: 60_000 });

test('am Gerät eingeschaltet, Home weiß es noch nicht: „Aus“ geht trotzdem raus', async () => {
  await slowPoll();
  d.z.werte['maschine.standby'].wert = false;
  await h.set('maschine', 'On', false);
  assert.deepEqual(intents(), ['standby']);
});

test('Nachsehen hängt: nichts senden, Fehler in Home', async () => {
  await slowPoll();
  d.hook = () => true;
  await assert.rejects(h.set('maschine', 'On', false), /-70402/);
  await sleep(300);
  assert.equal(d.posts.length, 0);
});

test('409 „läuft schon“ bei erreichtem Ziel ist kein Fehler', async () => {
  await slowPoll();
  d.z.werte['maschine.standby'].wert = false;
  d.hook = (req, _res, send) => req.method === 'POST' && (send(409, { fehler: 'läuft schon' }), true);
  await h.set('maschine', 'On', true);
  assert.equal(h.read('maschine', 'On'), true);
  assert.deepEqual(intents(), ['ein']);
});
