// Verbindung zur Maschine. Der ESP hat wenig RAM: Es läuft immer höchstens eine Anfrage, Befehle kommen vor
// Abfragen dran, und nichts wird selbsttätig wiederholt.

const HOME_SUFFIXES = ['.local', '.fritz.box', '.lan', '.home', '.home.arpa', '.internal', '.localdomain', '.speedport.ip'];
const MAX_BYTES = 128 * 1024;

function isPrivateIPv4(host) {
  const [a, b] = host.split('.').map(Number);
  return a === 10 || a === 127 || (a === 172 && b >= 16 && b <= 31) || (a === 192 && b === 168) || (a === 169 && b === 254);
}

/** „192.168.1.50“, „name.local:80“ → „http://…“. Wirft bei allem, was nicht klar im eigenen Netz liegt. */
export function parseAddress(input) {
  const text = String(input ?? '').trim();
  if (!text) throw new Error('Keine Adresse eingetragen');
  if (text.includes('://') && !/^http:\/\//i.test(text)) throw new Error('Nur http:// ist möglich');
  let url;
  try {
    url = new URL(text.includes('://') ? text : `http://${text}`);
  } catch {
    throw new Error(`Adresse „${text}“ ist ungültig`);
  }
  if (url.username || url.password || url.pathname !== '/' || url.search || url.hash) {
    throw new Error('Nur Host oder IP eintragen, ohne Pfad und Zugangsdaten');
  }
  const host = url.hostname.replace(/\.$/, '');
  let local;
  if (host.startsWith('[')) local = /^\[(::1\]|fe[89ab][0-9a-f]:|f[cd][0-9a-f]{2}:)/.test(host);
  else if (/^\d+\.\d+\.\d+\.\d+$/.test(host)) local = isPrivateIPv4(host);
  else local = !host.includes('.') || HOME_SUFFIXES.some((s) => host.endsWith(s));
  if (!local) throw new Error(`„${host}“ liegt nicht erkennbar im eigenen Netz`);
  return url.origin;
}

export class RequestError extends Error {
  /** @param {'netz'|'antwort'|'verfallen'|'beendet'} kind */
  constructor(message, kind) {
    super(message);
    this.kind = kind;
  }
}

export class Client {
  #queue = [];
  #busy = false;
  #stop = new AbortController();

  /** headers: zusätzliche Kopfzeilen für jede Anfrage (Platz für ein späteres Zugangskennwort). */
  constructor(base, { timeoutMs = 12000, headers = {} } = {}) {
    this.base = base;
    this.timeoutMs = timeoutMs;
    this.headers = headers;
  }

  /** Mit expiresMs: Nachsehen für einen Befehl, geht wie dieser vor die regelmäßige Abfrage. */
  get(path, { expiresMs } = {}) {
    return this.#enqueue({ method: 'GET', path, urgent: expiresMs !== undefined }, expiresMs);
  }

  /** Befehl: geht vor Abfragen. Ist er nach expiresMs noch nicht gesendet, verfällt er. */
  post(path, body, { expiresMs }) {
    return this.#enqueue({ method: 'POST', path, body, urgent: true }, expiresMs);
  }

  close() {
    this.#stop.abort();
    for (const job of this.#queue.splice(0)) {
      clearTimeout(job.expiry);
      job.reject(new RequestError('Homebridge wird beendet', 'beendet'));
    }
  }

  #enqueue(request, expiresMs) {
    return new Promise((resolve, reject) => {
      const job = { ...request, resolve, reject };
      if (expiresMs !== undefined) {
        job.expiry = setTimeout(() => {
          this.#queue.splice(this.#queue.indexOf(job), 1);
          reject(new RequestError('Maschine antwortet zu langsam, Befehl nicht gesendet', 'verfallen'));
        }, Math.max(0, expiresMs));
      }
      const firstPoll = job.urgent ? this.#queue.findIndex((j) => !j.urgent) : -1;
      if (firstPoll < 0) this.#queue.push(job);
      else this.#queue.splice(firstPoll, 0, job);
      this.#next();
    });
  }

  async #next() {
    if (this.#busy) return;
    const job = this.#queue.shift();
    if (!job) return;
    this.#busy = true;
    clearTimeout(job.expiry);
    try {
      job.resolve(await this.#send(job));
    } catch (error) {
      job.reject(error);
    } finally {
      this.#busy = false;
      this.#next();
    }
  }

  /** → { status, data }. data ist null, wenn eine Fehlerantwort kein JSON ist. */
  async #send({ method, path, body }) {
    let status;
    let text;
    try {
      const response = await fetch(this.base + path, {
        method,
        headers: {
          ...this.headers,
          accept: 'application/json',
          connection: 'close',
          ...(body ? { 'content-type': 'application/json' } : {}),
        },
        body: body ? JSON.stringify(body) : undefined,
        redirect: 'error',
        signal: AbortSignal.any([this.#stop.signal, AbortSignal.timeout(this.timeoutMs)]),
      });
      status = response.status;
      const chunks = [];
      let size = 0;
      for await (const chunk of response.body ?? []) {
        size += chunk.length;
        if (size > MAX_BYTES) throw new RequestError('Antwort zu groß', 'antwort');
        chunks.push(chunk);
      }
      text = Buffer.concat(chunks).toString('utf8');
    } catch (error) {
      if (error instanceof RequestError) throw error;
      if (error.name === 'TimeoutError') throw new RequestError('Zeitlimit überschritten', 'netz');
      throw new RequestError(error.cause?.code ?? error.cause?.message ?? error.message, 'netz');
    }
    try {
      return { status, data: JSON.parse(text) };
    } catch {
      if (status >= 200 && status < 300) throw new RequestError('Antwort ist kein gültiges JSON', 'antwort');
      return { status, data: null };
    }
  }
}
