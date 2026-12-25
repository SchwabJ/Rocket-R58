// Unterseite „Kennwort“ (Einstellungen › Verbindungen): setzen, ändern, entfernen. Ab Werk gibt es keines.
import { setHTML, toast } from "../app.js";
import { kopfInfo } from "../ui.js";
import { zugang, feld, BENUTZER } from "../zugang.js";
import { t } from "../sprache.js";

const INFO = t("Mit Kennwort darf jeder im WLAN die Maschine weiter bedienen und ansehen. Einstellungen, Automatiken, WLAN, Apple Home und Updates ändert nur, wer sich an seinem Gerät einmal angemeldet hat.\nEin neues Kennwort meldet alle anderen Geräte ab.\nVergessen: Maschine von Hand in Standby schalten (nicht über die Zeitschaltung), dann den Brühhebel dreimal innerhalb von 10 Sekunden heben. Danach gibt es kein Kennwort mehr.\nDie Verbindung im WLAN ist nicht verschlüsselt. Nimm ein Kennwort, das du sonst nirgends benutzt.");

export default function seite() {
  let el, da = null;
  const v = id => el.querySelector(id)?.value ?? "";
  function zeichnen() {
    if (!el || da === null) return;
    setHTML(el, `<div class="eng"><form>${kopfInfo(da ? t("Kennwort ändern") : t("Kennwort setzen"), INFO)}${BENUTZER}
      <div class="liste">${da ? feld("zg-alt", t("Bisher")) : ""}${feld("zg-neu", t("Neu"), "new-password", t("mindestens 6 Zeichen"))}${feld("zg-noch", t("Wiederholen"), "new-password")}</div>
      <div class="wlan-knoepfe"><button class="knopf haupt">${t("Speichern")}</button>${da ? '<button type="button" class="wlan-textknopf" data-weg>' + t("Kennwort entfernen") + '</button>' : ""}</div></form></div>`);
  }
  async function tun(koerper, text) {
    const knoepfe = el.querySelectorAll(".wlan-knoepfe button");
    knoepfe.forEach(k => { k.disabled = true; });
    try {
      da = (await zugang(koerper)).kennwort;
      el._html = null;          // Felder leeren, auch wenn die Seite gleich aussieht
      toast(text);
      zeichnen();
    } catch (e) { toast(e.message, true); }
    el?.querySelectorAll(".wlan-knoepfe button").forEach(k => { k.disabled = false; });
  }
  return {
    async aufbauen(x) {
      el = x;
      el.addEventListener("submit", e => {
        e.preventDefault();
        if (v("#zg-neu").length < 6) return toast(t("Mindestens 6 Zeichen."), true);
        if (v("#zg-neu") !== v("#zg-noch")) return toast(t("Die Kennwörter sind verschieden."), true);
        tun({ aktion: "setzen", kennwort: v("#zg-alt"), neu: v("#zg-neu") }, da ? t("Kennwort geändert") : t("Kennwort gesetzt"));
      });
      el.addEventListener("click", e => {
        if (!e.target.closest("[data-weg]")) return;
        if (!v("#zg-alt")) return toast(t("Erst das bisherige Kennwort eintragen."), true);
        tun({ aktion: "entfernen", kennwort: v("#zg-alt") }, t("Kennwort entfernt"));
      });
      try { da = (await zugang()).kennwort; zeichnen(); } catch (e) { toast(e.message, true); }
    },
    abbauen() { el = null; },
  };
}
