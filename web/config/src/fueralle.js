// ThinkKira – „Für alle übernehmen“: Im ThinkKira-Programm (PC/Android) können mehrere Geräte gleichzeitig verbunden
// sein (window.ThinkKiraHost.alle()). Eine Einstellung oder ein Design lässt sich dann an mehrere Geräte schicken.
// Dieses Gerät speichert wie gewohnt (o.hier), jedes weitere bekommt eine eigene kurze Verbindung über das Programm.
// SPDX-License-Identifier: GPL-3.0-only
import { MeshDevice } from "@meshtastic/core";
import { el } from "./form.js";
import { kiraHost } from "./devicebar.js";

const KIRA_PORT = 287;
const CONFIGURED = 7;
const warte = (ms) => new Promise((r) => setTimeout(r, ms));
const icon = (n) => el("i", { class: "fas " + n, "aria-hidden": "true" });
const typName = (g) => ({ m5: "M5", sx: "SX", gat: "GAT" })[g] ?? g ?? "";

// Alle verbundenen Geräte (mit dem aktiven), wenn es mehr als eins gibt
export function verbundeneGeraete() {
  const h = kiraHost();
  if (!h?.alle) return [];
  const a = h.alle();
  return a.length > 1 ? a : [];
}

// Mit einem verbundenen Gerät kurz arbeiten: fn(device, kira) – kira(cmd) schickt einen ThinkKira-Befehl
export async function anGeraet(id, fn) {
  const transport = await kiraHost().transport(id);
  const device = new MeshDevice(transport);
  try {
    await new Promise((ok, fail) => {
      const t = setTimeout(() => fail(new Error("Gerät antwortet nicht.")), 30000);
      device.events.onDeviceStatus.subscribe((s) => s === CONFIGURED && (clearTimeout(t), ok()));
      device.configure().catch(() => {});
    });
    const kira = (cmd) => device.sendPacket(new TextEncoder().encode(cmd), KIRA_PORT, "self", 0, false, false).catch((e) => console.warn(e));
    const leise = (p) => p?.catch?.((e) => console.warn("Für alle:", e));
    leise(fn(device, kira));
    // fertig, wenn alles zum Gerät geschrieben ist
    const t0 = Date.now();
    while (device.queue?.queue?.some((q) => !q.sent)) {
      if (Date.now() - t0 > 60000) throw new Error("Das Gerät nimmt keine Daten an.");
      await warte(100);
    }
    await warte(300);
  } finally {
    try {
      device.complete?.();
    } catch {}
    try {
      await transport.disconnect();
    } catch {}
  }
}

// Einstellungen speichern (wie im Konfigurator: Bearbeiten beginnen, setzen, übernehmen)
export const einstellungen = (fn) => (d) => {
  d.beginEditSettings?.().catch?.(() => {});
  fn(d);
  return d.commitEditSettings();
};

// Knopf „Für alle übernehmen“ – nur sichtbar, wenn mehrere Geräte verbunden sind.
// o: { was (Text, z. B. „Funk (LoRa)“), gleicherTyp (nur Geräte desselben Typs), hier() (dieses Gerät, Promise),
//      senden(device, kira) (weitere Geräte), klasse }
export function fuerAlleKnopf(o) {
  const h = kiraHost();
  const alle = verbundeneGeraete();
  if (!alle.length) return null;
  if (o.gleicherTyp && !alle.some((g) => g.id !== h.id && g.geraet === h.geraet)) return null; // kein weiteres Gerät dieses Typs
  return el("button", { type: "button", class: "btn btn-sm btn-outline-info tk-fa-knopf " + (o.klasse ?? "ms-2 mt-2"), onclick: () => fuerAlleDialog(o) }, icon("fa-layer-group me-1"), "Für alle übernehmen");
}

export function fuerAlleDialog(o) {
  const h = kiraHost();
  const geraete = verbundeneGeraete();
  if (!geraete.length) return;
  const typ = h.geraet;
  const zeilen = geraete.map((g) => {
    const hier = g.id === h.id;
    const passt = !o.gleicherTyp || g.geraet === typ;
    const box = el("input", { type: "checkbox", class: "form-check-input", checked: passt ? "" : null, disabled: passt ? null : "" });
    const info = el("small", {}, [typName(g.geraet), hier ? "dieses Gerät" : null, passt ? null : "anderer Typ – wird übersprungen"].filter(Boolean).join(" · "));
    const ende = el("span", { class: "tk-fa-ende" });
    const zeile = el("label", { class: "tk-fa-zeile" + (passt ? "" : " aus") }, box, el("span", { class: "tk-fa-text" }, el("b", {}, g.name || g.id), info), ende);
    box.addEventListener("change", zaehlen);
    return { g, hier, box, ende, zeile };
  });
  const los = el("button", { type: "button", class: "btn btn-primary" });
  const zu = el("button", { type: "button", class: "btn btn-outline-secondary", onclick: () => huelle.remove() }, "Schließen");
  function zaehlen() {
    const n = zeilen.filter((z) => z.box.checked).length;
    los.disabled = !n;
    los.replaceChildren(icon("fa-paper-plane me-1"), n === 1 ? "An 1 Gerät senden" : `An ${n} Geräte senden`);
  }
  zaehlen();
  los.addEventListener("click", async () => {
    los.disabled = true;
    zu.disabled = true;
    zeilen.forEach((z) => (z.box.disabled = true));
    let gut = 0,
      schlecht = 0;
    for (const z of zeilen) {
      if (!z.box.checked) continue;
      z.ende.replaceChildren(el("span", { class: "spinner-border spinner-border-sm", "aria-hidden": "true" }));
      try {
        if (z.hier) {
          document.activeElement?.blur?.(); // Konfigurator zeigt den Zustand sonst am Knopf des Dialogs
          await Promise.race([o.hier(), warte(10000)]); // Gerät bestätigt nicht immer
        }
        else await anGeraet(z.g.id, o.senden);
        z.ende.replaceChildren(icon("fa-check text-success"));
        gut++;
      } catch (e) {
        z.ende.replaceChildren(el("span", { class: "text-danger small", title: String(e?.message ?? e) }, icon("fa-times me-1"), "Fehler"));
        schlecht++;
      }
    }
    fuss.replaceChildren(el("div", { class: "small " + (schlecht ? "text-warning" : "text-success") }, schlecht ? `${gut} übernommen, ${schlecht} mit Fehler.` : `An ${gut} ${gut === 1 ? "Gerät" : "Geräte"} übertragen.`), zu);
    zu.disabled = false;
  });
  const fuss = el("div", { class: "tk-fa-fuss" }, zu, los);
  const blatt = el(
    "div",
    { class: "tk-fa-blatt", role: "dialog", "aria-modal": "true", "aria-label": "Für alle übernehmen" },
    el("div", { class: "tk-fa-kopf" }, icon("fa-layer-group"), el("b", {}, "Für alle übernehmen")),
    el("div", { class: "tk-fa-was" }, o.was),
    el("div", { class: "small text-muted" }, "Diese Geräte bekommen die Einstellung:"),
    el("div", { class: "tk-fa-liste" }, ...zeilen.map((z) => z.zeile)),
    fuss,
  );
  const huelle = el("div", { class: "tk-fa-huelle", onclick: (e) => e.target === huelle && !zu.disabled && huelle.remove() }, blatt);
  document.body.append(huelle);
  los.focus();
}
