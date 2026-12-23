// ThinkKira – fester Standort: für Geräte ohne GPS oder ohne Empfang von Hand eingetragen. Das Gerät nutzt ihn dann überall
// als eigene Position (Wetter, Entfernung, Meldungen ins Mesh) und behält ihn nach einem Neustart.
// Der Schalter allein (Config „fixedPosition“) reicht nicht: Ohne Koordinaten hätte das Gerät weiter keine Position.
// Datei ist in ThinkKiraM5, ThinkKiraSX und ThinkKiraGAT gleich.
// SPDX-License-Identifier: GPL-3.0-only
import { el, group } from "./form.js";
import { geschrieben } from "./speichern.js";

// „52.3906, 13.0645“ · „52,3906 13,0645“ · „52.39° N, 13.06° E“ → { lat, lon }, sonst null
export function koordinaten(text) {
  const t = String(text ?? "").trim();
  if (!t || /[^\d\s.,;°+\-NSEWO]/i.test(t)) return null;
  const punkt = t.includes(".");
  const teile = [...t.matchAll(punkt ? /([+-]?\d+(?:\.\d+)?)\s*°?\s*([NSEWO])?/gi : /([+-]?\d+(?:,\d+)?)\s*°?\s*([NSEWO])?/gi)];
  if (teile.length !== 2) return null;
  const [lat, lon] = teile.map(([, z, r]) => Number(z.replace(",", ".")) * (/[SW]/i.test(r ?? "") ? -1 : 1));
  if (Math.abs(lat) > 90 || Math.abs(lon) > 180 || (!lat && !lon)) return null;
  return { lat, lon };
}
export const koordinatenText = (p) => `${p.lat.toFixed(5)}, ${p.lon.toFixed(5)}`;

// Standort dieses Handys. Im PC-Programm gibt es keinen.
export const kannOrten = () => !window.thinkkira && "geolocation" in navigator;
export function orten() {
  return new Promise((ok, nein) =>
    navigator.geolocation.getCurrentPosition((p) => ok({ lat: p.coords.latitude, lon: p.coords.longitude }), nein, { enableHighAccuracy: true, maximumAge: 60000, timeout: 20000 }),
  );
}
export function ortenKnopf(feld, toast) {
  if (!kannOrten()) return null;
  const b = el("button", { type: "button", class: "btn btn-sm btn-outline-secondary me-2 mt-2", style: "white-space:nowrap" }, el("i", { class: "fas fa-crosshairs me-1" }), "Meinen Standort einsetzen");
  b.addEventListener("click", async () => {
    b.disabled = true;
    try {
      feld.value = koordinatenText(await orten());
      feld.dispatchEvent(new Event("input", { bubbles: true }));
    } catch {
      toast("Kein Standort. Bitte den Standort im Handy oder Browser erlauben oder von Hand eintragen.", true);
    }
    b.disabled = false;
  });
  return b;
}

// Kasten auf der Seite GPS/Standort
export function festerStandortBox({ state, toast, renderSoon }) {
  const pos = state.config.position;
  if (!pos) return null;
  const eigen = state.nodes.get(state.myNodeNum);
  const p = eigen?.position;
  const jetzt = pos.fixedPosition && (p?.latitudeI || p?.longitudeI) ? { lat: p.latitudeI / 1e7, lon: p.longitudeI / 1e7 } : null;
  const feld = el("input", { type: "text", id: "tk-fest", class: "form-control form-control-sm", placeholder: "52.39060, 13.06450", autocomplete: "off", value: state.festEntwurf ?? (jetzt ? koordinatenText(jetzt) : "") });
  feld.addEventListener("input", () => (state.festEntwurf = feld.value));
  const knopf = (text, ic, art, fn) => el("button", { type: "button", class: `btn btn-sm btn-${art} me-2 mt-2`, style: "white-space:nowrap", onclick: fn }, el("i", { class: `fas ${ic} me-1` }), text);
  // Direkt senden, nicht über withEdit(): Der Befehl speichert selbst, und das Gerät startet dabei nicht neu
  const senden = async (befehl, an, position) => {
    const d = state.device;
    if (!d) return toast("Bitte zuerst das Gerät verbinden.", true);
    let fehler = false;
    befehl(d).catch((e) => (fehler ||= e instanceof Error || (!!e?.error && e.error !== 3))); // 3 = Zeitüberschreitung, siehe withEdit()
    if (!(await geschrieben(d)) || fehler) return toast("Nicht gespeichert: Das Gerät nimmt keine Daten an.", true);
    toast(an ? "Fester Standort gespeichert." : "Fester Standort ist aus.");
    state.config.position.fixedPosition = an;
    if (eigen) eigen.position = position;
    state.festEntwurf = null;
    renderSoon();
  };
  const speichern = () => {
    const k = koordinaten(feld.value);
    if (!k) return toast("Bitte Breite und Länge eintragen, zum Beispiel 52.3906, 13.0645.", true);
    return senden((d) => d.setFixedPosition(k.lat, k.lon), true, { ...p, latitudeI: Math.round(k.lat * 1e7), longitudeI: Math.round(k.lon * 1e7) });
  };
  const aus = () => senden((d) => d.removeFixedPosition(), false, undefined);
  return group(
    "Fester Standort",
    el("div", { class: "form-text mb-2" }, "Für ein Gerät ohne GPS oder ohne Empfang: Es nutzt dann immer diese Position, auch für andere im Mesh sichtbar. Die Zahlen bekommst du in Google Maps mit einem Rechtsklick auf den Ort."),
    el("div", { class: "mb-2" }, el("label", { class: "form-label small mb-1", for: "tk-fest" }, "Breite, Länge"), feld),
    el("div", { class: "small text-muted" }, pos.fixedPosition ? (jetzt ? "Fester Standort ist an." : "Fester Standort ist an, aber ohne Position.") : "Fester Standort ist aus."),
    knopf("Standort speichern", "fa-save", "primary", speichern),
    ortenKnopf(feld, toast),
    pos.fixedPosition ? knopf("Ausschalten", "fa-times", "outline-secondary", aus) : null,
  );
}
