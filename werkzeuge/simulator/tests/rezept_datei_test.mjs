// Tauschformat der Rezepte (firmware/n/web/rezept_datei.js): ausgeben, einlesen, planen. Läuft mit node ohne Browser.
// Aufruf: node rezept_datei_test.mjs <Pfad zu rezept_datei.js>. Ausgabe: ein JSON-Objekt.
const m = await import(process.argv[2]);
const basis = { kurzname: "Huila", bohne: "Huila", dosis_g: 18, ausbeute_g: 36.5, ziel_von_s: 27, ziel_bis_s: 30, kaffee_soll: 94,
  dampf_soll: 124, vorbruehen_an: true, vorbruehen_ms: 3000, vorbruehen_pause_ms: 5000, mahlgrad: "12", notiz: "nussig\nweich" };
const datei = (rezepte, extra = {}) => JSON.stringify({ format: "espresso-rezepte", version: 1, rezepte, ...extra });
const aus = {};
aus.ausgabe = m.ausgeben([{ ...basis, id: 7, bestes_nr: 3, roester: null, fremd: "x" }]);
aus.rund = m.einlesen(aus.ausgabe);
aus.zehntel = m.einlesen(datei([{ ...basis, vorbruehen_ms: 2300, vorbruehen_pause_ms: 3700 }]));
aus.ende = [m.einlesen(m.ausgeben([{ ...basis, ende_art: "zuerst", ende_s: 38 }])), m.einlesen(datei([{ ...basis, ende_art: "immer", ende_s: 2 }]))];
aus.namen = [m.dateiname([{ kurzname: "Maisto Crema!" }]), m.dateiname([{ kurzname: "../../<x>" }]), m.dateiname([{ kurzname: "a" }, { kurzname: "b" }])];
aus.fehler = ["kein json", "[]", "{}", datei([]), datei([basis], { version: 2 }), datei([basis], { format: "etwas" }),
  datei(Array.from({ length: 101 }, () => basis)), " ".repeat(m.GRENZE + 1)].map(t => m.einlesen(t).fehler || null);
aus.boese = m.einlesen(datei([{ kurzname: "<img onerror>", bohne: "<script>x()</script>", dosis_g: "18", ausbeute_g: -1, ziel_von_s: 27,
  kaffee_soll: 94.5, dampf_soll: true, vorbruehen_an: true, vorbruehen_ms: 400, vorbruehen_pause_ms: 3000, notiz: "a\u0000b",
  mahlgrad: ["x"], getraenk: "g".repeat(25), roestdatum: "2026-02-30", constructor: 1 },
  { kurzname: 5 }, { kurzname: "" }, null, "x", [1], { kurzname: "ä".repeat(17) }]).replace('"constructor":1', '"__proto__":{"kurzname":"p"},"constructor":1'));
const vierzig = m.einlesen(datei(Array.from({ length: 40 }, (_, i) => ({ kurzname: `R${i}` }))));
aus.vierzig = m.planen(vierzig.rezepte, [{ id: 1, kurzname: "Alt" }], 32);
const da = [{ id: 1, ...basis, bestes_nr: 4 }, { id: 2, kurzname: "Sechzehnzeichen!", dosis_g: 17 }];
aus.gleich = m.planen(m.einlesen(datei([basis])).rezepte, da, 32);
const anders = [{ ...basis, dosis_g: 19 }, { kurzname: "Sechzehnzeichen!" }, { kurzname: "Neu" }, { kurzname: "Neu" }, { kurzname: "Neu", dosis_g: 9 }];
aus.anders = m.planen(m.einlesen(datei(anders)).rezepte, da, 32);
const nachher = [...da, ...aus.anders.neu.map((r, i) => ({ id: 10 + i, ...r }))];
aus.nochmal = m.planen(m.einlesen(datei(anders)).rezepte, nachher, 32);
console.log(JSON.stringify(aus));
