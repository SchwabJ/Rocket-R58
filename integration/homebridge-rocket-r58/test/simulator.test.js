// Gegen den Python-Simulator des Projekts (werkzeuge/simulator), mit derselben API wie die Maschine.
import assert from 'node:assert/strict';
import { spawn } from 'node:child_process';
import { existsSync } from 'node:fs';
import { mkdtemp, rm } from 'node:fs/promises';
import net from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { once } from 'node:events';
import { after, before, describe, test } from 'node:test';
import { fileURLToPath } from 'node:url';
import { sleep, start, until } from './helpers.js';

const SIM = fileURLToPath(new URL('../../../werkzeuge/simulator/sim.py', import.meta.url));

async function freePort() {
  const s = net.createServer().listen(0, '127.0.0.1');
  await once(s, 'listening');
  const { port } = s.address();
  s.close();
  return port;
}

async function simulator(args) {
  const dir = await mkdtemp(join(tmpdir(), 'r58-'));
  const port = await freePort();
  const child = spawn('python3', [SIM, ...args, '--port', String(port), '--link-port', '0', '--vorlauf', '0',
    '--einstellungen', join(dir, 'e.json')], { stdio: ['ignore', 'pipe', 'inherit'] });
  await once(child.stdout, 'data');
  const base = `127.0.0.1:${port}`;
  return {
    base,
    api: async (path, body) =>
      (await fetch(`http://${base}${path}`, body && { method: 'POST', body: JSON.stringify(body) })).json(),
    async stop() {
      child.kill();
      await once(child, 'exit');
      await rm(dir, { recursive: true, force: true });
    },
  };
}

const slow = { timing: { expiresMs: 3000, onSetMs: 4000, holdMs: 8000, holdOnMs: 8000 }, pollMs: 200 };

for (const [name, args] of [
  ['Rockets Software (--stufe 5)', ['--demo', '--stufe', '5']],
  ['eigene Software (--platine cn4)', ['--stufe', '5', '--platine', 'cn4']],
]) {
  describe(name, { skip: !existsSync(SIM) && 'Simulator nicht vorhanden' }, () => {
    let sim;
    let h;
    before(async () => {
      sim = await simulator(args);
      h = start(sim.base, slow);
      await until(() => h.part('kaffeekessel') && h.read('kaffeekessel', 'TargetTemperature') !== 'keine Antwort', 'Abfrage', 10000);
    });
    after(async () => { h.stop(); await sim.stop(); });

    test('Grenzen und Werte entsprechen der API', async () => {
      const z = await sim.api('/api/v1/zustand');
      for (const [key, art, id] of [['kaffeekessel', 'soll_kaffee', 'kessel.kaffee.soll'], ['dampfkessel', 'soll_dampf', 'kessel.dampf.soll']]) {
        const { minValue, maxValue } = h.char(key, 'TargetTemperature').props;
        assert.deepEqual([minValue, maxValue], z.absichten[art].bereich);
        assert.equal(h.read(key, 'TargetTemperature'), z.werte[id].wert);
      }
      console.log(`Teile: ${[...h.api.accessories.values()].map((a) => a.displayName).join(', ')}`);
    });

    test('Soll stellen, Standby und Ein kommen in der Maschine an', async () => {
      const value = async (id) => (await sim.api('/api/v1/zustand')).werte[id].wert;
      const confirmed = async (id, wanted) => {
        const end = Date.now() + 10000;
        while ((await value(id)) !== wanted) {
          assert.ok(Date.now() < end, `${id} wurde nicht ${wanted}: ${h.lines.join('\n')}`);
          await sleep(100);
        }
      };
      const target = h.char('kaffeekessel', 'TargetTemperature').props.minValue + 2;
      await h.set('kaffeekessel', 'TargetTemperature', target);
      await confirmed('kessel.kaffee.soll', target);
      await h.set('maschine', 'On', false);
      await confirmed('maschine.standby', true);
      await until(() => h.read('maschine', 'On') === false, 'aus in Home', 10000);
      await h.set('maschine', 'On', true);
      await confirmed('maschine.standby', false);
      await until(() => h.read('maschine', 'On') === true, 'ein in Home', 10000);
    });

    test('Dampfkessel aus und wieder ein, Thermostat bleibt lesbar', async () => {
      for (const on of [false, true]) {
        await h.set('dampfkessel', 'TargetHeatingCoolingState', on ? 1 : 0);
        const end = Date.now() + 10000;
        while ((await sim.api('/api/v1/zustand')).werte['kessel.dampf.an'].wert !== on) {
          assert.ok(Date.now() < end, `Dampfkessel wurde nicht ${on}: ${h.lines.join('\n')}`);
          await sleep(100);
        }
        await until(() => h.read('dampfschalter', 'On') === on, 'Schalter folgt', 10000);
        assert.equal(h.read('dampfkessel', 'TargetHeatingCoolingState'), on ? 1 : 0);
        assert.equal(typeof h.read('dampfkessel', 'CurrentTemperature'), 'number');
      }
    });

    test('Mühle erscheint nach dem Einrichten und schaltet', async () => {
      await sim.api('/api/v1/muehle', { aktion: 'einrichten', typ: 'shelly', adresse: '192.168.1.50' });
      await until(() => h.part('muehle') && h.read('muehle', 'On') === false, 'Mühle');
      await h.set('muehle', 'On', true);
      assert.equal((await sim.api('/api/v1/muehle')).an, true);
    });
  });
}
