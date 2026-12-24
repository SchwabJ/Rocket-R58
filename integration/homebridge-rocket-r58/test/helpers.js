// Kleines Homebridge/HAP zum Testen ohne Abhängigkeiten, dazu eine Attrappe der Maschine.
import { EventEmitter, once } from 'node:events';
import http from 'node:http';
import { RocketPlatform } from '../lib/platform.js';

class Characteristic {
  value = null;
  props = {};
  error = null;
  onGet(fn) { this.getter = fn; return this; }
  onSet(fn) { this.setter = fn; return this; }
  setProps(p) { Object.assign(this.props, p); return this; }
}

class Service {
  #map = new Map();
  getCharacteristic(type) {
    const name = String(type);
    if (!this.#map.has(name)) this.#map.set(name, new Characteristic());
    return this.#map.get(name);
  }
  updateCharacteristic(name, v) {
    const c = this.getCharacteristic(name);
    if (v instanceof Error) c.error = v;
    else { c.error = null; c.value = v; }
    return this;
  }
  setCharacteristic(name, v) { return this.updateCharacteristic(name, v); }
}

class Accessory {
  services = new Map([['AccessoryInformation', new Service()]]);
  constructor(displayName, UUID) { Object.assign(this, { displayName, UUID }); }
  getService(type) { return this.services.get(type); }
  addService(type) { const s = new Service(); this.services.set(type, s); return s; }
  removeService(s) { for (const [k, v] of this.services) if (v === s) this.services.delete(k); }
}

const names = (extra) => new Proxy(extra, { get: (t, k) => (k in t ? t[k] : String(k)) });

export class HapStatusError extends Error {
  constructor(status) { super(`HAP ${status}`); this.hapStatus = status; }
}

export function fakeApi() {
  const api = new EventEmitter();
  api.accessories = new Map();
  api.platformAccessory = Accessory;
  api.registerPlatformAccessories = (_p, _n, list) => list.forEach((a) => api.accessories.set(a.UUID, a));
  api.unregisterPlatformAccessories = (_p, _n, list) => list.forEach((a) => api.accessories.delete(a.UUID));
  api.updatePlatformAccessories = () => {};
  api.hap = {
    uuid: { generate: (s) => s },
    HapStatusError,
    HAPStatus: { SERVICE_COMMUNICATION_FAILURE: -70402 },
    Service: names({}),
    Characteristic: names({
      TargetHeatingCoolingState: Object.assign(new String('TargetHeatingCoolingState'), { OFF: 0, HEAT: 1 }),
      TemperatureDisplayUnits: Object.assign(new String('TemperatureDisplayUnits'), { CELSIUS: 0 }),
      ContactSensorState: Object.assign(new String('ContactSensorState'), { CONTACT_DETECTED: 0, CONTACT_NOT_DETECTED: 1 }),
    }),
  };
  return api;
}

export const FAST = { debounceMs: 30, expiresMs: 250, onSetMs: 400, writeBackMs: 10, fastPollMs: 30, maxBackoffMs: 200, holdMs: 600, holdOnMs: 900 };

export function start(address, { config = {}, timing = {}, pollMs = 60, timeoutMs = 2000, api = fakeApi(), cached = [] } = {}) {
  const lines = [];
  const log = Object.fromEntries(['info', 'warn', 'error', 'debug'].map((l) => [l, (m) => lines.push(`${l}: ${m}`)]));
  const platform = new RocketPlatform(log, { name: 'Rocket R58', host: address, ...config }, api, {
    timing: { ...FAST, ...timing }, pollMs, timeoutMs,
  });
  cached.forEach((a) => platform.configureAccessory(a));
  api.emit('didFinishLaunching');

  const part = (key) => api.accessories.get(`homebridge-rocket-r58:${key}`);
  const char = (key, name) => {
    const acc = part(key);
    if (!acc) return undefined;
    for (const [type, service] of acc.services) if (type !== 'AccessoryInformation') return service.getCharacteristic(name);
  };
  return {
    api, lines, platform, part, char,
    /** Wert wie Home ihn liest; 'keine Antwort' statt Ausnahme. */
    read(key, name) {
      try { return char(key, name).getter(); } catch (e) { if (e instanceof HapStatusError) return 'keine Antwort'; throw e; }
    },
    set: (key, name, v) => char(key, name).setter(v),
    stop: () => platform.stop(),
  };
}

export const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

export async function until(fn, what, ms = 5000) {
  const end = Date.now() + ms;
  while (Date.now() < end) {
    if (fn()) return;
    await sleep(10);
  }
  throw new Error(`Nicht eingetreten: ${what}`);
}

const HOME = ['.local', '.fritz.box', '.lan', '.home', '.home.arpa', '.internal', '.localdomain', '.speedport.ip'];

/** wie n_web_schreiben_erlaubt in firmware/n/components/n_kern/src/n_api.c */
function writeAllowed(host = '', origin) {
  if (origin && origin.split('://')[1] !== host) return false;
  const name = host.split(':')[0].replace(/\.$/, '');
  return !name || /^[\d.]+$/.test(name) || !name.includes('.') || HOME.some((s) => name.endsWith(s));
}

const w = (wert, status = 'belegt') => ({ wert, status });

export function zustand() {
  return {
    verbindung: { maschine: 'ok' },
    laufend: [],
    werte: {
      'maschine.standby': w(true), 'maschine.einheit': w('C'), 'maschine.gefahr': w(null, 'wahrscheinlich'),
      'kessel.kaffee.ist': w(93.5), 'kessel.kaffee.soll': w(96), 'kessel.kaffee.heizt': w(null, 'offen'),
      'kessel.dampf.ist': w(124), 'kessel.dampf.soll': w(124), 'kessel.dampf.heizt': w(true), 'kessel.dampf.an': w(true),
      'bereitschaft.phase': w('aus'), 'fehler.nummer': w(0), 'wartung.faellig': w(false),
    },
    absichten: {
      ein: {}, standby: {}, dampfkessel: {},
      soll_kaffee: { bereich: [90, 98] }, soll_dampf: { bereich: [117, 126] },
    },
  };
}

export async function dummy() {
  const d = {
    z: zustand(),
    mill: { eingerichtet: false, erreichbar: false, an: null },
    posts: [], gets: 0, headers: [], open: 0, maxOpen: 0,
    /** (req, res) → true, wenn die Attrappe die Antwort selbst übernimmt */
    hook: null,
  };
  const server = http.createServer(async (req, res) => {
    d.headers.push(req.headers);
    let text = '';
    for await (const chunk of req) text += chunk;
    const send = (status, o) => { res.writeHead(status, { 'content-type': 'application/json' }); res.end(JSON.stringify(o)); };
    if (req.method === 'POST') d.posts.push({ path: req.url, body: JSON.parse(text) });
    else d.gets++;
    if (d.hook?.(req, res, send)) return;
    if (req.method === 'POST' && !writeAllowed(req.headers.host, req.headers.origin)) return send(403, { fehler: 'fremd', code: 'fremd' });
    if (req.url === '/api/v1/zustand') return send(200, d.z);
    if (req.url === '/api/v1/muehle' && req.method === 'GET') return d.mill ? send(200, d.mill) : send(404, { fehler: 'unbekannter Pfad' });
    if (req.url === '/api/v1/muehle') { d.mill.an = d.posts.at(-1).body.an; return send(202, { ok: true }); }
    if (req.url === '/api/v1/absicht') return send(202, { id: d.posts.length, zustand: 'ausstehend' });
    send(404, { fehler: 'unbekannter Pfad', code: 'pfad' });
  });
  server.on('connection', (socket) => {
    d.open++;
    d.maxOpen = Math.max(d.maxOpen, d.open);
    socket.on('close', () => d.open--);
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  d.address = `127.0.0.1:${server.address().port}`;
  d.close = async () => { server.closeAllConnections(); server.close(); };
  return d;
}
