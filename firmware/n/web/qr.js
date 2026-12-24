// QR-Code-Erzeuger ohne Bibliothek (ISO/IEC 18004), für den Matter-Kopplungscode auf der Seite System.
// Eigenständiges ES-Modul ohne DOM und ohne Import aus app.js, damit es auch in Node testbar ist.
// Umfang: alphanumerischer Modus und Byte-Modus (UTF-8), Versionen 1–10, Fehlerkorrektur L/M/Q/H,
// Reed-Solomon über GF(256) mit Polynom 0x11D, alle 8 Masken mit Strafpunkten nach der Norm.
// Die Matter-Nutzlast „MT:…“ besteht nur aus 0-9, A-Z, „-“, „.“ und „:“ und passt in den alphanumerischen Modus.

const ALNUM = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:";
const MAX_VERSION = 10;

// Je Version 1–10 (Index 0 unbenutzt): Fehlerkorrektur-Codewörter je Block und Anzahl Blöcke, Reihenfolge L, M, Q, H.
const EC_JE_BLOCK = {
  L: [0, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18],
  M: [0, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26],
  Q: [0, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24],
  H: [0, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28],
};
const BLOECKE = {
  L: [0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4],
  M: [0, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5],
  Q: [0, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8],
  H: [0, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8],
};
// Mittelpunkte der Ausrichtungsmuster je Version (Zeile und Spalte gleich).
const AUSRICHTUNG = [[], [], [6, 18], [6, 22], [6, 26], [6, 30], [6, 34], [6, 22, 38], [6, 24, 42], [6, 26, 46], [6, 28, 50]];
// Format-Kennbits der Fehlerkorrektur (nicht in Reihenfolge L, M, Q, H!).
const ECC_BITS = { L: 1, M: 0, Q: 3, H: 2 };

// ---------- GF(256) und Reed-Solomon ----------
const EXP = new Uint8Array(512), LOG = new Uint8Array(256);
(() => {
  let x = 1;
  for (let i = 0; i < 255; i++) {
    EXP[i] = x; LOG[x] = i;
    x <<= 1; if (x & 0x100) x ^= 0x11D;
  }
  for (let i = 255; i < 512; i++) EXP[i] = EXP[i - 255];
})();
const gfMul = (a, b) => (a === 0 || b === 0 ? 0 : EXP[LOG[a] + LOG[b]]);

// Generatorpolynom (x − α^0)(x − α^1)…(x − α^(n−1)), höchster Koeffizient zuerst.
function generator(n) {
  let g = [1];
  for (let i = 0; i < n; i++) {
    const neu = new Array(g.length + 1).fill(0);
    for (let j = 0; j < g.length; j++) {
      neu[j] ^= g[j];
      neu[j + 1] ^= gfMul(g[j], EXP[i]);
    }
    g = neu;
  }
  return g;
}

function rsRest(daten, n) {
  const g = generator(n), rest = new Array(n).fill(0);
  for (const b of daten) {
    const f = b ^ rest.shift();
    rest.push(0);
    for (let j = 0; j < n; j++) rest[j] ^= gfMul(g[j + 1], f);
  }
  return rest;
}

// ---------- Kapazität ----------
function rohModule(v) {
  let r = (16 * v + 128) * v + 64;
  if (v >= 2) {
    const n = Math.floor(v / 7) + 2;
    r -= (25 * n - 10) * n - 55;
    if (v >= 7) r -= 36;
  }
  return r;
}
const codewoerter = (v) => Math.floor(rohModule(v) / 8);
const datenCodewoerter = (v, ecc) => codewoerter(v) - EC_JE_BLOCK[ecc][v] * BLOECKE[ecc][v];

// ---------- Daten kodieren ----------
function bitsAnhaengen(bits, wert, laenge) {
  for (let i = laenge - 1; i >= 0; i--) bits.push((wert >>> i) & 1);
}

function utf8(text) {
  if (typeof TextEncoder !== "undefined") return Array.from(new TextEncoder().encode(text));
  return Array.from(unescape(encodeURIComponent(text)), (c) => c.charCodeAt(0));
}

function segment(text) {
  if ([...text].every((c) => ALNUM.includes(c))) {
    const bits = [];
    for (let i = 0; i + 1 < text.length; i += 2) bitsAnhaengen(bits, ALNUM.indexOf(text[i]) * 45 + ALNUM.indexOf(text[i + 1]), 11);
    if (text.length % 2) bitsAnhaengen(bits, ALNUM.indexOf(text[text.length - 1]), 6);
    return { modus: "alphanumerisch", kennung: 0b0010, anzahl: text.length, zaehlerBits: (v) => (v <= 9 ? 9 : 11), bits };
  }
  const bytes = utf8(text), bits = [];
  for (const b of bytes) bitsAnhaengen(bits, b, 8);
  return { modus: "byte", kennung: 0b0100, anzahl: bytes.length, zaehlerBits: (v) => (v <= 9 ? 8 : 16), bits };
}

function codewoerterBauen(seg, v, ecc) {
  const kapazitaet = datenCodewoerter(v, ecc) * 8;
  const bits = [];
  bitsAnhaengen(bits, seg.kennung, 4);
  bitsAnhaengen(bits, seg.anzahl, seg.zaehlerBits(v));
  bits.push(...seg.bits);
  bitsAnhaengen(bits, 0, Math.min(4, kapazitaet - bits.length));   // Abschluss
  while (bits.length % 8) bits.push(0);
  const daten = [];
  for (let i = 0; i < bits.length; i += 8) daten.push(bits.slice(i, i + 8).reduce((a, b) => (a << 1) | b, 0));
  for (let f = 0xEC; daten.length < kapazitaet / 8; f ^= 0xEC ^ 0x11) daten.push(f);   // Füllbytes EC, 11, EC, …

  // In Blöcke teilen, je Block Fehlerkorrektur anhängen, dann verschränken.
  const nBloecke = BLOECKE[ecc][v], nEc = EC_JE_BLOCK[ecc][v], gesamt = codewoerter(v);
  const kurz = nBloecke - (gesamt % nBloecke), kurzLaenge = Math.floor(gesamt / nBloecke) - nEc;
  const dBloecke = [], eBloecke = [];
  for (let b = 0, pos = 0; b < nBloecke; b++) {
    const l = kurzLaenge + (b < kurz ? 0 : 1);
    const d = daten.slice(pos, pos + l);
    pos += l;
    dBloecke.push(d);
    eBloecke.push(rsRest(d, nEc));
  }
  const aus = [];
  for (let i = 0; i <= kurzLaenge; i++) for (const d of dBloecke) if (i < d.length) aus.push(d[i]);
  for (let i = 0; i < nEc; i++) for (const e of eBloecke) aus.push(e[i]);
  return aus;
}

// ---------- Matrix ----------
// BCH-Codes für Format (15,5) und Version (18,6).
function formatBits(ecc, maske) {
  const d = (ECC_BITS[ecc] << 3) | maske;
  let r = d;
  for (let i = 0; i < 10; i++) r = (r << 1) ^ ((r >>> 9) * 0x537);
  return ((d << 10) | r) ^ 0x5412;
}

function versionBits(v) {
  let r = v;
  for (let i = 0; i < 12; i++) r = (r << 1) ^ ((r >>> 11) * 0x1F25);
  return (v << 12) | r;
}

const bit = (x, i) => ((x >>> i) & 1) !== 0;

const MASKEN = [
  (x, y) => (x + y) % 2 === 0,
  (x, y) => y % 2 === 0,
  (x, y) => x % 3 === 0,
  (x, y) => (x + y) % 3 === 0,
  (x, y) => (Math.floor(x / 3) + Math.floor(y / 2)) % 2 === 0,
  (x, y) => ((x * y) % 2) + ((x * y) % 3) === 0,
  (x, y) => (((x * y) % 2) + ((x * y) % 3)) % 2 === 0,
  (x, y) => (((x + y) % 2) + ((x * y) % 3)) % 2 === 0,
];

function grundgeruest(v) {
  const n = v * 4 + 17;
  const m = Array.from({ length: n }, () => new Array(n).fill(false));
  const fest = Array.from({ length: n }, () => new Array(n).fill(false));
  const setze = (x, y, dunkel) => { m[y][x] = dunkel; fest[y][x] = true; };

  // Taktmuster
  for (let i = 0; i < n; i++) { setze(6, i, i % 2 === 0); setze(i, 6, i % 2 === 0); }
  // Suchmuster mit Trennstreifen
  for (const [cx, cy] of [[3, 3], [n - 4, 3], [3, n - 4]]) {
    for (let dy = -4; dy <= 4; dy++) for (let dx = -4; dx <= 4; dx++) {
      const x = cx + dx, y = cy + dy;
      if (x < 0 || y < 0 || x >= n || y >= n) continue;
      const d = Math.max(Math.abs(dx), Math.abs(dy));
      setze(x, y, d !== 2 && d !== 4);
    }
  }
  // Ausrichtungsmuster (nicht über den Suchmustern)
  const pos = AUSRICHTUNG[v], k = pos.length;
  for (let i = 0; i < k; i++) for (let j = 0; j < k; j++) {
    if ((i === 0 && j === 0) || (i === 0 && j === k - 1) || (i === k - 1 && j === 0)) continue;
    for (let dy = -2; dy <= 2; dy++) for (let dx = -2; dx <= 2; dx++) setze(pos[i] + dx, pos[j] + dy, Math.max(Math.abs(dx), Math.abs(dy)) !== 1);
  }
  // Formatbereiche reservieren (Inhalt kommt nach der Maskenwahl) und dunkles Modul
  for (let i = 0; i < 9; i++) if (i !== 6) { setze(8, i, false); setze(i, 8, false); }   // 6 = Taktmuster
  for (let i = 0; i < 8; i++) { setze(n - 1 - i, 8, false); setze(8, n - 1 - i, false); }
  setze(8, n - 8, true);
  // Versionsinformation ab Version 7
  if (v >= 7) {
    const vb = versionBits(v);
    for (let i = 0; i < 18; i++) {
      const a = n - 11 + (i % 3), b = Math.floor(i / 3);
      setze(a, b, bit(vb, i)); setze(b, a, bit(vb, i));
    }
  }
  return { n, m, fest, setze };
}

function datenSetzen(g, cw) {
  const { n, m, fest } = g;
  let i = 0;
  for (let rechts = n - 1; rechts >= 1; rechts -= 2) {
    if (rechts === 6) rechts = 5;   // Taktspalte überspringen
    for (let s = 0; s < n; s++) for (let j = 0; j < 2; j++) {
      const x = rechts - j, aufwaerts = ((rechts + 1) & 2) === 0, y = aufwaerts ? n - 1 - s : s;
      if (fest[y][x]) continue;
      m[y][x] = i < cw.length * 8 ? bit(cw[i >>> 3], 7 - (i & 7)) : false;   // Restbits = hell
      i++;
    }
  }
}

function formatSetzen(g, ecc, maske) {
  const { n, setze } = g, f = formatBits(ecc, maske);
  for (let i = 0; i <= 5; i++) setze(8, i, bit(f, i));
  setze(8, 7, bit(f, 6)); setze(8, 8, bit(f, 7)); setze(7, 8, bit(f, 8));
  for (let i = 9; i < 15; i++) setze(14 - i, 8, bit(f, i));
  for (let i = 0; i < 8; i++) setze(n - 1 - i, 8, bit(f, i));
  for (let i = 8; i < 15; i++) setze(8, n - 15 + i, bit(f, i));
  setze(8, n - 8, true);
}

function maskieren(g, maske) {
  const { n, m, fest } = g, fn = MASKEN[maske];
  for (let y = 0; y < n; y++) for (let x = 0; x < n; x++) if (!fest[y][x] && fn(x, y)) m[y][x] = !m[y][x];
}

// Strafpunkte N1–N4 nach ISO/IEC 18004 §7.8.3.
function strafpunkte(m) {
  const n = m.length;
  let p = 0, dunkel = 0;
  const zeile = (y) => m[y], spalte = (x) => m.map((r) => r[x]);
  const linien = [];
  for (let i = 0; i < n; i++) linien.push(zeile(i), spalte(i));
  const MUSTER = [[1, 0, 1, 1, 1, 0, 1, 0, 0, 0, 0], [0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1]];
  for (const l of linien) {
    // N1: Läufe ab 5 gleichen Modulen
    let lauf = 1;
    for (let i = 1; i <= n; i++) {
      if (i < n && l[i] === l[i - 1]) lauf++;
      else { if (lauf >= 5) p += 3 + (lauf - 5); lauf = 1; }
    }
    // N3: suchmusterähnliche Folge 1:1:3:1:1 mit 4 hellen Modulen davor oder danach
    for (let i = 0; i + 11 <= n; i++) {
      for (const mu of MUSTER) if (mu.every((b, k) => (l[i + k] ? 1 : 0) === b)) p += 40;
    }
  }
  // N2: 2×2-Blöcke gleicher Farbe
  for (let y = 0; y < n - 1; y++) for (let x = 0; x < n - 1; x++) {
    const c = m[y][x];
    if (c === m[y][x + 1] && c === m[y + 1][x] && c === m[y + 1][x + 1]) p += 3;
  }
  // N4: Anteil dunkler Module
  for (const r of m) for (const c of r) if (c) dunkel++;
  const gesamt = n * n;
  p += Math.floor(Math.abs(dunkel * 20 - gesamt * 10) / gesamt) * 10;
  return p;
}

/**
 * Erzeugt die QR-Matrix für `text`.
 * optionen: ecc "L"|"M"|"Q"|"H" (Standard "M"), maske 0–7 oder -1 für automatisch, minVersion 1–10.
 * Rückgabe: { version, groesse, ecc, maske, modus, module: boolean[][] } (module[y][x], true = dunkel).
 */
export function qrMatrix(text, optionen = {}) {
  const ecc = optionen.ecc || "M";
  if (!(ecc in EC_JE_BLOCK)) throw new Error(`QR: unbekannte Fehlerkorrektur ${ecc}`);
  const maskeWunsch = optionen.maske ?? -1;
  if (!(maskeWunsch === -1 || (Number.isInteger(maskeWunsch) && maskeWunsch >= 0 && maskeWunsch <= 7))) throw new Error("QR: Maske muss 0–7 oder -1 sein");
  const seg = segment(String(text));
  let v = Math.max(1, optionen.minVersion || 1);
  for (; v <= MAX_VERSION; v++) {
    if (4 + seg.zaehlerBits(v) + seg.bits.length <= datenCodewoerter(v, ecc) * 8) break;
  }
  if (v > MAX_VERSION) throw new Error(`QR: Text zu lang für Version ${MAX_VERSION}-${ecc}`);
  const cw = codewoerterBauen(seg, v, ecc);

  let beste = null;
  for (let maske = 0; maske < 8; maske++) {
    if (maskeWunsch !== -1 && maske !== maskeWunsch) continue;
    const g = grundgeruest(v);
    datenSetzen(g, cw);
    maskieren(g, maske);
    formatSetzen(g, ecc, maske);
    const punkte = maskeWunsch === -1 ? strafpunkte(g.m) : 0;
    if (!beste || punkte < beste.punkte) beste = { punkte, maske, m: g.m };
  }
  return { version: v, groesse: v * 4 + 17, ecc, maske: beste.maske, modus: seg.modus, module: beste.m };
}

/**
 * SVG-Text des QR-Codes: dunkle Module (#000) auf Weiß mit 4 Modulen Ruhezone.
 * Größe per CSS oder optionen.px (Kantenlänge in Pixeln); ohne Angabe skaliert es auf 100 % Breite.
 */
export function qrSvg(text, optionen = {}) {
  const q = qrMatrix(text, optionen), rand = 4, k = q.groesse + 2 * rand;
  let d = "";
  for (let y = 0; y < q.groesse; y++) for (let x = 0; x < q.groesse; x++) {
    if (q.module[y][x]) d += `M${x + rand} ${y + rand}h1v1h-1z`;
  }
  const groesse = optionen.px ? ` width="${optionen.px}" height="${optionen.px}"` : "";
  const titel = optionen.titel ? `<title>${String(optionen.titel).replace(/[<&>"]/g, (c) => `&#${c.charCodeAt(0)};`)}</title>` : "";
  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${k} ${k}"${groesse} shape-rendering="crispEdges" role="img">${titel}`
    + `<rect width="${k}" height="${k}" fill="#fff"/><path d="${d}" fill="#000"/></svg>`;
}
