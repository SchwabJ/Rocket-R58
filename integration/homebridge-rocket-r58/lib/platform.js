import { Client, parseAddress } from './client.js';
import { createParts, observed } from './parts.js';

export const PLUGIN_NAME = 'homebridge-rocket-r58';
export const PLATFORM_NAME = 'RocketR58';

// HomeKit bricht einen Schaltbefehl nach 9 s ab. Darum: kurz sammeln, höchstens bis onSetMs auf das Ergebnis
// warten, und ein Befehl, der bis expiresMs nicht gesendet ist, verfällt (nie später doch noch schalten).
const TIMING = {
  debounceMs: 800,
  expiresMs: 6000,
  onSetMs: 7500,
  writeBackMs: 300,
  fastPollMs: 2000,
  maxBackoffMs: 60000,
  holdMs: 15000, // Frist einer Absicht: 10 s, „ein“ 30 s
  holdOnMs: 35000,
};

const clamp = (v, lo, hi, fallback) => (Number.isFinite(v) ? Math.min(hi, Math.max(lo, v)) : fallback);

/** HomeKit erlaubt in Namen nur Buchstaben, Ziffern, Leerzeichen und wenige Zeichen. */
const cleanName = (s) =>
  s.replace(/[^\p{L}\p{N} '.-]/gu, ' ').replace(/\s+/g, ' ').replace(/^[^\p{L}\p{N}]+|[^\p{L}\p{N}]+$/gu, '') || 'Rocket';

export class RocketPlatform {
  #cached = new Map(); // UUID → Accessory aus dem Cache von Homebridge
  #active = new Map(); // Teil → { accessory, service, bind, values, props }
  #wanted = new Map(); // Kanal → Wunsch, der noch gesammelt, gesendet oder von der Maschine bestätigt wird
  #state = { z: null, m: null };
  #timers = new Set();
  #pollTimer = null;
  #polling = false;
  #pollAgain = false;
  #failures = 0;
  #millFailures = 0;
  #reachable = null;
  #stopped = false;

  /** options nur für Tests (Homebridge übergibt drei Argumente). */
  constructor(log, config, api, options = {}) {
    this.log = log;
    this.api = api;
    this.config = config ?? {};
    this.timing = { ...TIMING, ...options.timing };
    this.pollMs = options.pollMs ?? clamp(this.config.pollSeconds, 5, 60, 10) * 1000;
    this.timeoutMs = options.timeoutMs ?? clamp(this.config.timeoutSeconds, 12, 60, 12) * 1000;
    this.parts = createParts({ readyAs: this.config.bereitAls });
    if (!config) return;
    api.on('didFinishLaunching', () => this.#start());
    api.on('shutdown', () => this.stop());
  }

  configureAccessory(accessory) {
    this.#cached.set(accessory.UUID, accessory);
  }

  stop() {
    this.#stopped = true;
    clearTimeout(this.#pollTimer);
    for (const timer of this.#timers) clearTimeout(timer);
    this.#timers.clear();
    this.client?.close();
  }

  // ------------------------------------------------------------ Aufbau

  #uuid(key) {
    // Fest je Teil, nicht von Adresse oder Name abhängig: sonst verlöre Home Räume und Automationen
    return this.api.hap.uuid.generate(`${PLUGIN_NAME}:${key}`);
  }

  #enabled(key) {
    return this.config.teile?.[key] !== false;
  }

  #start() {
    const keep = new Set(Object.keys(this.parts).filter((k) => this.#enabled(k)).map((k) => this.#uuid(k)));
    const gone = [...this.#cached.values()].filter((a) => !keep.has(a.UUID));
    if (gone.length) {
      this.api.unregisterPlatformAccessories(PLUGIN_NAME, PLATFORM_NAME, gone);
      for (const a of gone) this.#cached.delete(a.UUID);
    }
    // Teile aus dem Cache sofort bedienen: Sie zeigen „Keine Antwort“, bis die Maschine geantwortet hat
    for (const key of Object.keys(this.parts)) {
      const accessory = this.#cached.get(this.#uuid(key));
      if (accessory) this.#attach(key, accessory);
    }
    try {
      this.client = new Client(parseAddress(this.config.host), { timeoutMs: this.timeoutMs });
    } catch (error) {
      this.log.error(`Rocket R58: ${error.message}. Bitte die Einstellungen prüfen.`);
      return;
    }
    this.#poll();
  }

  #attach(key, accessory) {
    const { hap } = this.api;
    const C = hap.Characteristic;
    const { service, bind } = this.parts[key].setup(hap, accessory, (channel, v) => this.#command(channel, v));
    accessory
      .getService(hap.Service.AccessoryInformation)
      .setCharacteristic(C.Manufacturer, 'Eigenbau')
      .setCharacteristic(C.Model, 'Rocket R58 mit ESP32')
      .setCharacteristic(C.SerialNumber, `r58-${key}`);
    const entry = { accessory, service, bind, values: null, props: null };
    for (const [name, onSet] of Object.entries(bind)) {
      const characteristic = service.getCharacteristic(C[name]);
      characteristic.onGet(() => {
        if (!entry.values) throw this.#noResponse();
        return entry.values[name];
      });
      if (onSet) characteristic.onSet(onSet);
    }
    this.#active.set(key, entry);
  }

  #add(key) {
    const name = cleanName(`${this.config.name || 'Rocket R58'} ${this.parts[key].label}`);
    const accessory = new this.api.platformAccessory(name, this.#uuid(key));
    this.#attach(key, accessory);
    this.#cached.set(accessory.UUID, accessory);
    this.api.registerPlatformAccessories(PLUGIN_NAME, PLATFORM_NAME, [accessory]);
    this.log.info(`Neu in Home: ${name}`);
  }

  #remove(key) {
    const uuid = this.#uuid(key);
    const accessory = this.#cached.get(uuid);
    if (!accessory) return;
    this.log.info(`Entfällt: ${accessory.displayName} (von der Maschine nicht angeboten)`);
    this.api.unregisterPlatformAccessories(PLUGIN_NAME, PLATFORM_NAME, [accessory]);
    this.#cached.delete(uuid);
    this.#active.delete(key);
  }

  #noResponse() {
    return new this.api.hap.HapStatusError(this.api.hap.HAPStatus.SERVICE_COMMUNICATION_FAILURE);
  }

  // ------------------------------------------------------------ Anzeige

  /** Was Home zeigen soll: den offenen Wunsch, sonst den gemeldeten Stand. */
  #shown(channel) {
    const { z, m } = this.#state;
    const real = channel === 'muehle' ? (m?.an ?? null) : z ? observed[channel](z) : null;
    const wish = this.#wanted.get(channel);
    return wish && real !== null ? wish.value : real;
  }

  #render() {
    const { hap } = this.api;
    let changedProps = false;
    for (const key of Object.keys(this.parts)) {
      if (!this.#enabled(key)) continue;
      const part = this.parts[key];
      const exists = part.exists(this.#state);
      if (exists === false) {
        this.#remove(key);
        continue;
      }
      if (exists === true && !this.#active.has(key)) this.#add(key);
      const entry = this.#active.get(key);
      if (!entry) continue;
      const values = exists === true ? part.read(this.#state, hap, (c) => this.#shown(c)) : null;
      if (values && part.props) {
        const props = part.props(this.#state, hap, values);
        const fingerprint = JSON.stringify(props);
        if (entry.props !== fingerprint) {
          entry.props = fingerprint;
          changedProps = true;
          for (const [name, p] of Object.entries(props)) entry.service.getCharacteristic(hap.Characteristic[name]).setProps(p);
          // setProps allein meldet Apple Home keine neue Konfiguration, das hier schon (neue Grenzen ohne Neustart)
          entry.service.setPrimaryService?.(true);
        }
      }
      this.#push(entry, values);
    }
    if (changedProps) this.api.updatePlatformAccessories([...this.#cached.values()]);
  }

  #push(entry, values) {
    const wasOnline = entry.values !== null;
    entry.values = values;
    for (const name of Object.keys(entry.bind)) {
      if (values) entry.service.updateCharacteristic(this.api.hap.Characteristic[name], values[name]);
      else if (wasOnline) entry.service.updateCharacteristic(this.api.hap.Characteristic[name], this.#noResponse());
    }
  }

  // ------------------------------------------------------------ Abfrage

  #later(ms, fn) {
    const timer = setTimeout(() => {
      this.#timers.delete(timer);
      fn();
    }, ms);
    this.#timers.add(timer);
    return timer;
  }

  #schedule(ms) {
    if (this.#stopped) return;
    clearTimeout(this.#pollTimer);
    this.#pollTimer = setTimeout(() => this.#poll(), ms);
  }

  #pollSoon() {
    if (this.#polling) this.#pollAgain = true;
    else this.#schedule(this.timing.fastPollMs);
  }

  async #poll() {
    if (this.#stopped || this.#polling) return;
    this.#polling = true;
    try {
      await this.#pollMachine();
      if (this.#failures === 0 && this.#enabled('muehle')) await this.#pollMill();
      if (this.#stopped) return;
      this.#settle();
      this.#render();
    } catch (error) {
      this.log.error(`Rocket R58: ${error.stack ?? error.message}`);
    } finally {
      this.#polling = false;
      const backoff = Math.min(this.pollMs * 2 ** Math.max(0, this.#failures - 1), Math.max(this.pollMs, this.timing.maxBackoffMs));
      const fast = this.#pollAgain || [...this.#wanted.values()].some((w) => w.sent);
      this.#pollAgain = false;
      this.#schedule(this.#failures ? backoff : fast ? this.timing.fastPollMs : this.pollMs);
    }
  }

  async #pollMachine() {
    let problem;
    try {
      const { status, data } = await this.client.get('/api/v1/zustand');
      if (status === 200 && data?.werte && data.verbindung) {
        this.#state.z = data;
        this.#failures = 0;
      } else {
        problem = `unerwartete Antwort (${status})`;
      }
    } catch (error) {
      problem = error.message;
    }
    if (problem) this.#failures++;
    // Ein einzelner Aussetzer im WLAN ändert noch nichts, ab dem zweiten in Folge gilt die Maschine als weg
    if (this.#failures >= 2 || (this.#failures && !this.#state.z)) {
      this.#state = { z: null, m: null };
      this.#dropWishes('Maschine nicht erreichbar');
    }
    const reachable = problem ? (this.#state.z ? this.#reachable : problem) : (this.#state.z.verbindung.maschine === 'ok' || 'ESP antwortet, die Maschine selbst ist still');
    if (reachable !== this.#reachable) {
      if (reachable === true) this.log.info('Verbindung zur Maschine steht');
      else this.log.warn(`Keine Daten von der Maschine: ${reachable}`);
      this.#reachable = reachable;
    }
  }

  async #pollMill() {
    try {
      const { status, data } = await this.client.get('/api/v1/muehle');
      if (status === 404) this.#state.m = 'absent';
      else if (status === 200 && typeof data?.eingerichtet === 'boolean') this.#state.m = data;
      else throw new Error(`unerwartete Antwort (${status})`);
      this.#millFailures = 0;
    } catch (error) {
      this.log.debug(`Mühle: ${error.message}`);
      if (++this.#millFailures >= 2) this.#state.m = null;
    }
  }

  // ------------------------------------------------------------ Befehle

  /** Prüft gesendete Wünsche: bestätigt, gescheitert oder überfällig → ab dann wieder der echte Stand. */
  #settle() {
    const { z, m } = this.#state;
    for (const [channel, wish] of this.#wanted) {
      if (wish.until === undefined) continue; // noch nicht gesendet oder noch ohne Antwort
      const entry = wish.id === undefined ? undefined : z?.laufend?.find((e) => e.id === wish.id);
      const real = channel === 'muehle' ? m?.an : z && observed[channel](z);
      if (entry?.zustand === 'gescheitert') {
        this.log.warn(`Befehl „${channel}“ gescheitert: ${entry.grund}`);
      } else if (entry?.zustand === 'erledigt' || (!entry && real === wish.value)) {
        this.log.debug(`Befehl „${channel}“ bestätigt`);
      } else if (Date.now() > wish.until) {
        this.log.warn(`Befehl „${channel}“ nicht bestätigt, es gilt wieder der gemeldete Stand`);
      } else {
        continue;
      }
      this.#wanted.delete(channel);
    }
  }

  /** Verwirft offene Wünsche. Nichts davon wird je nachgeholt. */
  #dropWishes(reason) {
    for (const wish of this.#wanted.values()) {
      clearTimeout(wish.timer);
      if (!wish.sent) wish.done(new Error(reason));
    }
    this.#wanted.clear();
  }

  /** onSet: schnelle Folgen (Schieberegler) zusammenfassen, Ablehnungen in Home sichtbar machen. */
  async #command(channel, value) {
    const previous = this.#wanted.get(channel);
    if (previous && !previous.sent) {
      clearTimeout(previous.timer);
      previous.done(); // ersetzt: nur der neueste Wert wird gesendet
    }
    let done;
    const result = new Promise((resolve) => {
      done = (error) => resolve(error ?? null);
    });
    // supersedes: Es ist schon etwas unterwegs, dann auch „gleich dem gemeldeten Stand“ senden
    const wish = { value, done, sent: false, supersedes: Boolean(previous?.sent || previous?.supersedes) };
    this.#wanted.set(channel, wish);
    wish.timer = this.#later(this.timing.debounceMs, () => this.#send(channel, wish));

    let waiting = true;
    result.then((error) => {
      if (!error) return;
      this.log.warn(`Befehl „${channel}“ abgelehnt: ${error.message}`);
      // Echten Stand zurückschreiben, nachdem HomeKit die Fehlermeldung bekommen hat
      this.#later(waiting ? this.timing.writeBackMs : 0, () => this.#render());
    });
    let limit;
    const error = await Promise.race([result, new Promise((resolve) => (limit = this.#later(this.timing.onSetMs, resolve)))]);
    clearTimeout(limit);
    this.#timers.delete(limit);
    waiting = false;
    if (error) throw this.#noResponse();
  }

  /** Frisch bei der Maschine nachsehen: Der Stand der letzten Abfrage kann schon überholt sein. */
  async #fresh(channel, expiresMs) {
    const mill = channel === 'muehle';
    const { status, data } = await this.client.get(mill ? '/api/v1/muehle' : '/api/v1/zustand', { expiresMs });
    if (status !== 200 || (mill ? !data?.erreichbar : data?.verbindung?.maschine !== 'ok' || !data.werte)) {
      throw new Error(mill ? 'Mühle nicht erreichbar' : 'Maschine nicht erreichbar');
    }
    this.#state[mill ? 'm' : 'z'] = data;
    return mill ? data.an : observed[channel](data);
  }

  /** Wie #fresh, aber nur bis zum Ablauf der Frist: Dann erfährt Home den Fehler noch rechtzeitig. */
  async #freshBefore(channel, deadline) {
    let timer;
    const late = new Promise((_resolve, reject) => {
      timer = this.#later(Math.max(0, deadline - Date.now()), () =>
        reject(new Error('Maschine antwortet zu langsam, Befehl nicht gesendet')));
    });
    try {
      return await Promise.race([this.#fresh(channel, deadline - Date.now()), late]);
    } finally {
      clearTimeout(timer);
      this.#timers.delete(timer);
    }
  }

  async #send(channel, wish) {
    const { z, m } = this.#state;
    // Frist für Nachsehen und Senden zusammen: Danach geht nichts mehr hinaus
    const deadline = Date.now() + this.timing.expiresMs;
    const current = () => this.#wanted.get(channel) === wish;
    const settled = () => {
      this.#wanted.delete(channel);
      wish.done();
      this.#render();
    };
    try {
      const mill = channel === 'muehle';
      const alive = mill ? m?.eingerichtet && m.erreichbar : z?.verbindung.maschine === 'ok';
      if (!alive) throw new Error(mill ? 'Mühle nicht erreichbar' : 'Maschine nicht erreichbar');
      const real = mill ? m.an : observed[channel](z);
      if (real === wish.value && !wish.supersedes) {
        // Nur nach frischem Nachsehen nichts senden: Sonst bliebe z. B. „Aus“ liegen, weil jemand am Gerät eingeschaltet hat
        const fresh = await this.#freshBefore(channel, deadline);
        if (!current()) return;
        if (fresh === wish.value) return settled();
      }
      if (Date.now() >= deadline) throw new Error('Maschine antwortet zu langsam, Befehl nicht gesendet');
      wish.sent = true;
      const [path, body] = mill
        ? ['/api/v1/muehle', { aktion: 'schalten', an: wish.value }]
        : [
            '/api/v1/absicht',
            channel === 'maschine' ? { art: wish.value ? 'ein' : 'standby' } : { art: channel, wert: wish.value },
          ];
      const { status, data } = await this.client.post(path, body, { expiresMs: deadline - Date.now() });
      if (status !== 202) {
        // „läuft schon“: Ist das Ziel bereits erreicht, ist der Befehl erfüllt
        const reached = status === 409 && (await this.#fresh(channel, this.timing.expiresMs).catch(() => null)) === wish.value;
        if (!reached) throw new Error(data?.fehler ?? `Antwort ${status}`);
        if (current()) return settled();
        return wish.done();
      }
      wish.id = data?.id;
      wish.until = Date.now() + (channel === 'maschine' && wish.value ? this.timing.holdOnMs : this.timing.holdMs);
      wish.done();
      this.#render(); // der angenommene Wunsch gilt jetzt auch beim Lesen
      this.#pollSoon();
    } catch (error) {
      if (this.#wanted.get(channel) === wish) this.#wanted.delete(channel);
      wish.done(error);
      // Ob der Befehl ankam, ist nach einem Netzfehler offen: nie wiederholen, nur nachsehen
      this.#pollSoon();
    }
  }
}
