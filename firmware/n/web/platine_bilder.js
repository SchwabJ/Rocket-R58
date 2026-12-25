// Bilder für die Handgriffe an der Hauptplatine, als SVG im Modul: Der ESP ist dabei stromlos oder schweigt, nachladen ginge nicht.
// Lage der Stecker in mm, Ursprung links unten, Bauteilseite von oben, CN3 oben, Z3 unten (nur zur Orientierung).
// Belegung CNP: 1 = 3,3 V am Tisch, 2 frei, 3 = GND, 4 = BKGD.
// Drähte am Zero: 3V3 an CNP 1, GND an CNP 3, GP10 an CNP 4, Brücke von GND auf GP10.
// Farben nur über Variablen von app.css: Rot = 3,3 V, Grau = GND, Kupfer = BKGD und „hier“, Violett = Brücke.
import { esc } from "./app.js";
import { t as tr } from "./sprache.js";

const B = 92, H = 107;                       // Umriss in mm
const y = v => H - v;                        // mm nach oben → SVG nach unten
// Mitte [x, y], Größe [b, h], Beschriftung und wo sie steht (u = darunter, o = darüber, r = rechts, l = links)
const STECKER = {
  CN3: [29, 97.5, 26, 9, "u"], CN1: [69.4, 101, 9, 8, "u"], CN2: [81, 101, 9, 8, "u"], CN5: [69, 87.5, 13, 7, "u"], CN9: [84, 87.5, 13, 7, "u"],
  CN4: [84, 74.1, 13, 5, "u"], CN7: [5.6, 49.4, 8, 9, "u"], CN8: [15.4, 49.4, 8, 9, "r"], Z3: [40.5, 12.2, 43, 9, "o"], CNP: [13.9, 70, 4, 11, "r"],
};
const FEST = `<rect x="27.5" y="${y(82)}" width="11" height="11" rx="1" class="b-teil"/><text x="33" y="${y(74.6)}" class="b-klein">${tr("Chip")}</text>
  <rect x="62" y="${y(63)}" width="29" height="36" rx="1.5" class="b-teil"/><rect x="8" y="${y(39)}" width="26" height="22" rx="1" class="b-teil"/><rect x="36" y="${y(47)}" width="12" height="30" rx="1" class="b-teil"/>
  <ellipse cx="4.6" cy="${y(88)}" rx="3" ry="8.5" class="b-teil"/><rect x="77" y="${y(26)}" width="11" height="24" rx="1" class="b-teil"/>`;

/**
 * Hauptplatine von oben, CN3 oben. zeigen: { Stecker: Zustand } mit hier (leuchtet), an (gesteckt), ab (bleibt leer, durchgestrichen).
 * Nicht genannte Stecker stehen nur blass da.
 */
export function brett(zeigen, titel) {
  const s = Object.entries(STECKER).map(([n, [mx, my, b, h, wo]]) => {
    const z = zeigen[n] || "", x0 = mx - b / 2, y0 = y(my) - h / 2;
    const [tx, ty, anker] = { u: [mx, y0 + h + 4.4, "middle"], o: [mx, y0 - 1.8, "middle"], r: [x0 + b + 1.6, y(my) + 1.5, "start"], l: [x0 - 1.6, y(my) + 1.5, "end"] }[wo];
    return `<g class="b-stecker ${z}"><rect x="${x0}" y="${y0}" width="${b}" height="${h}" rx="1"/>${z === "ab" ? `<path d="M${x0 + 1.4} ${y0 + 1.4}L${x0 + b - 1.4} ${y0 + h - 1.4}M${x0 + b - 1.4} ${y0 + 1.4}L${x0 + 1.4} ${y0 + h - 1.4}"/>` : ""}${z || n === "CNP" ? `<text x="${tx}" y="${ty}" text-anchor="${anker}">${n}</text>` : ""}</g>`;
  }).join("");
  return `<svg class="bild brett" viewBox="-2 -2 ${B + 4} ${H + 4}" role="img" aria-label="${esc(titel)}"><rect x="0" y="0" width="${B}" height="${H}" rx="2" class="b-platine"/>${FEST}${s}</svg>`;
}

/** Netzstecker neben der Steckdose; an = true: Pfeil zur Dose (einstecken), sonst weg davon. */
export function netzstecker(an, titel) {
  const x = an ? 112 : 142;
  return `<svg class="bild" viewBox="0 0 320 170" role="img" aria-label="${esc(titel)}">
    <rect x="18" y="35" width="84" height="100" rx="16" class="b-flaeche"/><circle cx="60" cy="85" r="30" class="b-dose"/><circle cx="50" cy="85" r="4" class="b-loch"/><circle cx="70" cy="85" r="4" class="b-loch"/>
    <g transform="translate(${x} 0)"><path d="M0 74h24M0 96h24" class="b-stift"/><rect x="24" y="55" width="46" height="60" rx="12" class="b-koerper"/><path d="M70 85h30c24 0 20 34 46 34h${an ? 34 : 6}" class="b-kabel"/></g>
    <path d="${an ? "M196 30H128m16-14-18 14 18 14" : "M128 30h68m-16-14 18 14-18 14"}" class="b-pfeil"/></svg>`;
}

// ESP32-S3-Zero: Stifte links und rechts von oben nach unten, USB oben
const LINKS = ["5V", "GND", "3V3", "1", "2", "3", "4", "5", "6"], RECHTS = ["TX", "RX", "13", "12", "11", "10", "9", "8", "7"];
const PY = i => 58 + i * 20;                 // Höhe des Stifts i
/**
 * ESP32-S3-Zero, bei draehte mit den drei Drähten zu CNP. o: { draehte, bruecke: "steckt" | "weg" | "", usb: "ab" | "an" | "steckt" }
 *   usb: ab = Stecker mit Pfeil weg vom ESP, an = Pfeil zum ESP, steckt = nur gesteckt.
 * Die Brücke läuft zwischen den Beschriftungen durch, damit GND und 10 lesbar bleiben.
 */
export function zero({ draehte, bruecke, usb }, titel) {
  const hell = { GND: draehte || bruecke, "3V3": draehte, 10: draehte || bruecke };
  const stift = (n, i, x, tx, a) => `<circle cx="${x}" cy="${PY(i)}" r="4.5" class="b-pin${hell[n] ? "" : " b-frei"}"/><text x="${tx}" y="${PY(i) + 4.5}" text-anchor="${a}" class="${hell[n] ? "b-hell" : "b-blass"}">${n}</text>`;
  const usbTeil = `<g transform="translate(0 ${usb === "steckt" ? 0 : -14})"><rect x="147" y="20" width="26" height="15" rx="3" class="b-stahl"/><rect x="152" y="-18" width="16" height="38" class="b-koerper"/></g>`
    + (usb === "steckt" ? "" : `<path d="${usb === "ab" ? "M196 22V-10m-10 11 10-12 10 12" : "M196-12v32m-10-11 10 12 10-12"}" class="b-pfeil"/>`);
  // CNP: vier Stifte untereinander, 1 oben, wie auf der Platine
  const CX = 150, CY = i => 278 + i * 21;
  const cnp = `<rect x="${CX - 10}" y="265" width="20" height="89" rx="3" class="b-teil"/><text x="${CX}" y="258" text-anchor="middle" class="b-hell">${tr("CNP")}</text>`
    + [["1", "3,3 V"], ["2", tr("bleibt frei")], ["3", "GND"], ["4", "BKGD"]].map(([n, t], i) => `<circle cx="${CX}" cy="${CY(i)}" r="5" class="b-pin${i === 1 ? " b-frei" : ""}"/><text x="${CX + 17}" y="${CY(i) + 4.5}" class="${i === 1 ? "b-blass" : "b-hell"}">${n} · ${t}</text>`).join("");
  const wege = draehte ? `<path d="M116 ${PY(2)}H76V${CY(0)}H${CX - 5}" class="b-draht v33"/><path d="M116 ${PY(1)}H50V${CY(2)}H${CX - 5}" class="b-draht gnd"/>
    <path d="M204 ${PY(5)}H270V${CY(3) + 26}H${CX}V${CY(3) + 5}" class="b-draht bkgd"/><path d="M99 ${PY(0) - 7}l14 14m0-14-14 14" class="b-nie"/>` : "";
  const weg = `M116 ${PY(1)}v10H160V${PY(5) - 10}H204v10`;
  const bk = bruecke ? `<path d="${weg}" class="b-bruecke${bruecke === "weg" ? " weg" : ""}"/>` + (bruecke === "weg" ? `<path d="M222 ${PY(5)}h34m-11-10 12 10-12 10" class="b-pfeil"/>` : "") : "";
  return `<svg class="bild zero" viewBox="${draehte ? "30 -36 260 414" : "0 -36 320 284"}" role="img" aria-label="${esc(titel)}">
    ${usbTeil}<rect x="116" y="32" width="88" height="208" rx="6" class="b-platine"/>${draehte ? cnp : ""}
    ${LINKS.map((n, i) => stift(n, i, 116, 127, "start")).join("")}${RECHTS.map((n, i) => stift(n, i, 204, 193, "end")).join("")}${wege}${bk}</svg>`;
}

/**
 * Messpunkte für die fünf Messungen: CN4 (Pin 1 rechts, Pin 4 links; CN10 daneben sieht genauso aus) und der Chip mit Pin 44
 * an der oberen Kante ganz links. CN3 oben (hardware/anschluss_zero/LIESMICH.md §1, pins.md „Lage“: Pin 1–11 links abwärts,
 * 34–44 oben nach links). Die Lage von CN4 und Chip zueinander ist nicht maßstäblich.
 */
export function messpunkte(titel) {
  const loch = (x, k) => `<circle cx="${x}" cy="46" r="9" class="b-pin ${k}"/>`;
  const oben = Array.from({ length: 11 }, (_, i) => `<rect x="${91 + i * 13}" y="146" width="8" height="18" rx="2" class="${i ? "b-stahl" : "b-pin"}"/>`).join("");
  const links = Array.from({ length: 11 }, (_, i) => `<rect x="69" y="${171 + i * 11}" width="18" height="6" rx="2" class="b-stahl"/>`).join("");
  return `<svg class="bild" viewBox="0 0 320 300" role="img" aria-label="${esc(titel)}">
    <rect x="1" y="20" width="318" height="78" rx="6" class="b-platine"/><text x="160" y="13" text-anchor="middle" class="b-blass">${tr("CN3 oben ↑")}</text>
    <rect x="12" y="28" width="122" height="36" rx="4" class="b-teil"/>${[31, 59, 87, 115].map(x => loch(x, "b-frei")).join("")}<text x="73" y="86" text-anchor="middle" class="b-blass">${tr("CN10 nicht")}</text>
    <rect x="178" y="28" width="134" height="36" rx="4" class="b-teil"/>${loch(198, "gnd")}${loch(229, "b-frei")}${loch(260, "b-frei")}${loch(292, "v33")}
    <text x="198" y="86" text-anchor="middle" class="b-hell">4</text><text x="245" y="86" text-anchor="middle" class="b-hell">${tr("CN4")}</text><text x="292" y="86" text-anchor="middle" class="b-hell">1</text>
    <rect x="85" y="162" width="150" height="132" rx="6" class="b-teil"/><circle cx="101" cy="179" r="5" class="b-loch"/>${oben}${links}
    <text x="160" y="233" text-anchor="middle" class="b-hell">${tr("Chip")}</text>
    <path d="M95 126v16" class="b-draht bkgd"/><text x="95" y="120" text-anchor="middle" class="b-hell">44</text></svg>`;
}

/**
 * Z1 von unten, USB oben: die 5-V-Litze vom 5V-Punkt des Zero zu J1 „5V“ (hardware/anschluss_zero/bilder/rettung_z1_unten.png).
 * ab = true: die Litze kommt wieder heraus.
 */
export function z1Unten(titel, ab = false) {
  const punkt = (x, y, k) => `<circle cx="${x}" cy="${y}" r="9" class="b-pin ${k}"/>`;
  const zeilen = [["GND", "GND", 92], ["3V3", "TX", 124], ["", "RX", 156]];
  return `<svg class="bild" viewBox="0 0 320 210" role="img" aria-label="${esc(titel)}">
    <rect x="30" y="24" width="260" height="180" rx="8" class="b-platine"/><rect x="138" y="8" width="44" height="22" rx="4" class="b-stahl"/>
    <text x="160" y="193" text-anchor="middle" class="b-blass">${tr("Z1 von unten")}</text>
    ${punkt(130, 60, "v33")}${punkt(226, 60, "v33")}${zeilen.map(([z, j, y]) => punkt(130, y, "b-frei") + punkt(226, y, "b-frei")
      + `<text x="114" y="${y + 5}" text-anchor="end" class="b-blass">${z}</text><text x="242" y="${y + 5}" class="b-blass">${j}</text>`).join("")}
    <text x="114" y="65" text-anchor="end" class="b-hell">${tr("5V Zero")}</text><text x="242" y="65" class="b-hell">J1 5V</text>
    ${ab ? `<path d="M139 60h78" class="b-draht v33" stroke-dasharray="1 11" opacity=".6"/><path d="M178 56V34m-10 11 10-12 10 12" class="b-pfeil"/>` : `<path d="M135 60h86" class="b-draht v33"/>`}</svg>`;
}
