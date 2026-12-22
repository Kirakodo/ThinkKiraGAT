// ThinkKira – Einstellungen im ThinkKira-Programm (PC/Android): Suche, Gruppen und Karten-Zeilen mit aktuellem Wert,
// einfache Optionen als Schalter direkt in der Liste. Am Handy öffnet ein Tipp den Bereich (mit Zurück-Pfeil),
// am PC (ab 900 px) steht die Liste links und der Bereich rechts. Aussehen kommt vom Programm (CSS-Klassen tk-e-*).
// Datei ist in ThinkKiraM5, ThinkKiraSX und ThinkKiraGAT gleich.
// SPDX-License-Identifier: GPL-3.0-only
import { el } from "./form.js";
import { humanize, enumLabel } from "./labels.js";

// ---------- Helfer für die Werte in der Liste ----------
const kurz = (t) => t.replace(/ \(.*\)$/, ""); // „Weit / schnell (Standard)“ → „Weit / schnell“
export const enumText = (schema, n) => {
  const v = schema.values.find((x) => x.number === (n ?? 0));
  return v ? kurz(enumLabel(v)) : "";
};
export const werte = (...t) => t.filter(Boolean).join(" · ");
// Feldnamen eines Bereichs (für die Suche: „Hops“ findet „Funk“)
export const feldNamen = (schema, ohne = []) => schema.fields.filter((f) => !f.deprecated && !f.oneof && !ohne.includes(f.localName)).map((f) => humanize(f.localName));

// Funk-Seite in Abschnitte teilen: [Titel, Felder, die dort NICHT stehen]
const FUNK = [
  ["Netz", ["region", "usePreset", "modemPreset", "hopLimit"]],
  ["Senden", ["txEnabled", "txPower"]],
  ["MQTT", ["ignoreMqtt", "configOkToMqtt"]],
];
export function funkAbschnitte(schema, ohne = []) {
  const alle = schema.fields.map((f) => f.localName);
  const vergeben = FUNK.flatMap(([, f]) => f);
  const rest = alle.filter((n) => !vergeben.includes(n));
  return [...FUNK, ["Feineinstellung", rest]].map(([titel, f]) => [titel, alle.filter((n) => !f.includes(n) || ohne.includes(n))]);
}

export function dateiWaehlen(accept) {
  return new Promise((ok) => {
    const i = el("input", { type: "file", accept, class: "d-none" });
    const ende = (f) => (i.remove(), ok(f));
    i.addEventListener("change", () => ende(i.files[0] ?? null));
    i.addEventListener("cancel", () => ende(null));
    document.body.append(i);
    i.click();
  });
}

// ---------- Liste ----------
const ic = (n) => el("i", { class: "fas " + n, "aria-hidden": "true" });
let o = null; // zuletzt gezeigter Stand
let breit = null;
let uebersicht = true; // Handy: Liste (true) oder ein Bereich
let suchtext = "";
let rolle = 0; // Scroll-Stand der Liste am Handy
let stand = ""; // was die Liste gerade zeigt; nur bei Änderung neu bauen (sonst gehen Tipps und Fokus verloren)
let teile = null;
let gezeigt = null; // Bereich, der gerade rechts steht

const alleZeilen = () => o.gruppen.flatMap((g) => g.zeilen.filter(Boolean));
const zeileMit = (id) => alleZeilen().find((z) => z.id === id);

async function tippen(id) {
  const z = zeileMit(id);
  if (!z || gesperrt(z)) return;
  if (!z.aktion) {
    if (!breit.matches) rolle = window.scrollY;
    uebersicht = false;
    o.go(id);
    if (!breit.matches) window.scrollTo(0, 0);
    return;
  }
  document.activeElement?.blur?.(); // sonst zeigt „Speichere …“ seinen Zustand in der Zeile
  await z.aktion();
  (o.leise ?? o.rerender)();
}
async function schalten(id, wert) {
  await zeileMit(id)?.setzen(wert);
  stand = ""; // Schalter immer mit dem Stand des Geräts abgleichen
  (o.leise ?? o.rerender)();
}
const gesperrt = (z) => !!o.aus && !z.immer;

function zeile(z, treffer) {
  const aus = gesperrt(z);
  const klasse = "tk-e-zeile" + (z.gefahr ? " gefahr" : "") + (!o.aus && breit.matches && o.seite === z.id ? " aktiv" : "");
  const unter = treffer || (aus ? "" : z.wert);
  const text = el("span", { class: "tk-e-text" }, el("b", {}, z.titel), unter ? el("small", {}, unter) : null);
  if (z.setzen && !z.optionen) {
    const i = el("input", { type: "checkbox", role: "switch", class: "form-check-input", "data-id": z.id, disabled: aus ? "" : null, onchange: (e) => schalten(z.id, e.target.checked) });
    i.checked = !!z.an && !aus;
    return el("label", { class: klasse + (aus ? " aus" : "") }, ic(z.ic), text, el("span", { class: "form-switch" }, i));
  }
  if (z.optionen) {
    const s = el("select", { class: "form-select form-select-sm", "data-id": z.id, "aria-label": z.titel, onchange: (e) => schalten(z.id, e.target.value) }, ...z.optionen.map(([v, t]) => el("option", { value: v }, t)));
    s.value = z.an;
    return el("label", { class: klasse }, ic(z.ic), text, s);
  }
  return el(
    "button",
    { type: "button", class: klasse, "data-id": z.id, disabled: aus ? "" : null, "aria-current": klasse.endsWith(" aktiv") ? "true" : null, onclick: () => tippen(z.id) },
    ic(z.ic),
    text,
    z.neu ? el("span", { class: "badge text-bg-danger" }, String(z.neu)) : null,
    ic("fa-chevron-right tk-e-pfeil"),
  );
}

// Passt die Zeile zur Suche? Ergebnis: false, true (Name/Wert) oder der gefundene Feldname
function passt(z, q) {
  const hat = (t) => !!t && (t.toLowerCase().includes(q) || (o.tr?.(t) ?? "").toLowerCase().includes(q));
  if (!q || hat(z.titel) || (!gesperrt(z) && hat(z.wert))) return true;
  return z.suche?.find(hat) ?? false;
}

function listeZeigen() {
  const q = suchtext.trim().toLowerCase();
  const gruppen = o.gruppen
    .map((g) => ({ titel: g.titel, zeilen: g.zeilen.filter(Boolean).map((z) => [z, passt(z, q)]).filter(([, p]) => p) }))
    .filter((g) => g.zeilen.length);
  const neu = JSON.stringify([breit.matches, !!o.aus, o.seite, gruppen.map((g) => [g.titel, g.zeilen.map(([z, p]) => [z.id, z.titel, z.wert, z.an, z.neu, p])])]);
  if (neu === stand) return;
  stand = neu;
  const fokus = teile.gruppen.contains(document.activeElement) ? document.activeElement.dataset.id : null;
  teile.gruppen.replaceChildren(
    ...(gruppen.length
      ? gruppen.map((g) => el("section", { class: "tk-e-gruppe" }, el("h2", {}, g.titel), el("div", { class: "tk-e-karte" }, ...g.zeilen.map(([z, p]) => zeile(z, typeof p === "string" ? p : "")))))
      : [el("p", { class: "tk-e-leer" }, "Nichts gefunden. Versuche ein anderes Wort.")]),
  );
  if (fokus) teile.gruppen.querySelector(`[data-id="${fokus}"]`)?.focus({ preventScroll: true });
}

function bauen() {
  const feld = el("input", { type: "search", class: "tk-e-feld", placeholder: "Einstellungen suchen", "aria-label": "Einstellungen suchen", autocomplete: "off", enterkeyhint: "search" });
  feld.addEventListener("input", () => {
    suchtext = feld.value;
    listeZeigen();
  });
  const gruppen = el("div", { class: "tk-e-gruppen" });
  const links = el("div", { class: "tk-e-links" }, el("label", { class: "tk-e-suche" }, ic("fa-search"), feld), gruppen);
  const rechts = el("div", { class: "tk-e-inhalt" });
  teile = { box: el("div", { class: "tk-e" }, links, rechts), links, rechts, gruppen };
}

// Zeichnet die Einstellungen in root. Die Liste bleibt dabei stehen (Suchfeld, Scroll-Stand), nur Geändertes wird neu gebaut.
// neu = { oben: [Elemente darüber], aus (kein Gerät verbunden), seite, go(id), content(), rerender(), tr(text),
//   leise() (im Hintergrund auffrischen), still (offenen Bereich stehen lassen: dort wird gerade etwas geändert),
//   gruppen: [{ titel, zeilen: [{ id, titel, ic, wert, suche: [Wörter], neu (Anzahl), gefahr,
//     immer (geht auch ohne Gerät), aktion() | setzen(wert) + an [+ optionen: [[wert, text]]] }] }] }
export function einstellungenZeigen(root, neu) {
  o = neu;
  const app = window.ThinkKiraHost?.appZeilen?.();
  if (app?.length) o.gruppen = [...o.gruppen, { titel: "App", zeilen: app.map((z) => ({ ...z, immer: true })) }];
  if (!breit) {
    breit = matchMedia("(min-width: 900px)");
    breit.addEventListener("change", () => o.rerender());
  }
  if (!teile) bauen();
  const { box, links, rechts } = teile;
  if (o.aus) uebersicht = true;
  const detail = !o.aus && (breit.matches || !uebersicht);
  links.hidden = detail && !breit.matches;
  rechts.hidden = !detail;
  box.classList.toggle("tk-e-pc", breit.matches);
  if (box.parentNode !== root) root.replaceChildren(box);
  else for (const k of [...root.children]) if (k !== box) k.remove();
  box.before(...(o.oben ?? []).filter(Boolean));
  if (detail && o.still && rechts.childElementCount && gezeigt === o.seite) {
    // nur die Liste auffrischen
  } else if (detail) {
    gezeigt = o.seite;
    const titel = zeileMit(o.seite)?.titel ?? "";
    const zurueck = breit.matches
      ? null
      : el(
          "button",
          {
            type: "button",
            class: "tk-e-zurueck",
            "aria-label": "Zurück zur Übersicht",
            onclick: () => {
              uebersicht = true;
              o.rerender();
              window.scrollTo(0, rolle);
            },
          },
          ic("fa-chevron-left"),
        );
    rechts.replaceChildren(...[el("div", { class: "tk-e-kopf" }, ...[zurueck, el("h2", {}, titel)].filter(Boolean)), o.content()].filter(Boolean));
  } else rechts.replaceChildren();
  if (!links.hidden) listeZeigen();
}
