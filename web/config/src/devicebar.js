// ThinkKira – einheitliche Geräte-Leiste für Konfigurator, Designer und Karte: Verbinden (USB, Bluetooth, WLAN),
// Zustand, Trennen und darunter nach dem Verbinden ein aufklappbarer Bereich mit den Geräte-Aktionen der Seite.
// SPDX-License-Identifier: GPL-3.0-only
import { el } from "./form.js";

const icon = (n) => el("i", { class: "fas " + n + " me-1" });

// Knopf für den Aufklapp-Bereich (gleich aussehend auf allen Seiten)
export const barButton = (text, ic, kind, onclick, disabled = false, title = "") =>
  el("button", { type: "button", class: "btn btn-sm btn-" + kind + " me-2 mt-2", onclick, disabled: disabled ? "" : null, title: title || null }, icon(ic), text);

// o: { connected, busy, status, version, host, onHost(text), connect(kind), disconnect(), onError(text),
//      hint (Text ohne Verbindung), panel (Elemente nach dem Verbinden), panelOpen, onPanel(open),
//      kinds (Standard ["serial","ble","wlan"]), panelTitle, panelOffline (Bereich auch ohne Gerät zeigen, z. B. Designer: Datei öffnen geht immer) }
// Im ThinkKira-Programm (PC/Android) verbindet das Programm das Gerät einmal zentral (window.ThinkKiraHost).
// Die Leiste zeigt dann nur den Zustand und einen Knopf „Verbinden“; das Werkzeug verbindet sich von selbst mit.
export const kiraHost = () => (typeof window !== "undefined" && window.ThinkKiraHost?.version >= 1 ? window.ThinkKiraHost : null);
let hostBar = null; // zuletzt gezeigte Leiste (o)
let hostVersuch = 0;
function hostAuto(o) {
  const h = kiraHost();
  hostBar = o;
  if (!h || !h.verbunden || o.connected || o.busy || Date.now() - hostVersuch < 8000) return;
  hostVersuch = Date.now();
  queueMicrotask(() => o.connect("host"));
}
let hostHoert = false;
function hostBeobachten() {
  const h = kiraHost();
  if (!h || hostHoert) return;
  hostHoert = true;
  h.beiAenderung((s) => {
    if (s.verbunden && hostBar && !hostBar.connected && !hostBar.busy) {
      hostVersuch = 0;
      hostAuto(hostBar);
    } else if (!s.verbunden && hostBar?.connected) hostBar.disconnect?.();
  });
}

export function deviceBar(o) {
  const { connected, busy } = o;
  // Nur-USB-Leisten (Loader zum Aufspielen) verbinden weiter selbst per USB
  const host = (o.kinds ?? ["serial", "ble", "wlan"]).some((k) => k !== "serial") ? kiraHost() : null;
  if (host) {
    hostBeobachten();
    hostAuto(o);
    const text = connected ? o.status + (o.version ? " · ThinkKira " + o.version : "") : host.verbunden ? "verbinde …" : "nicht verbunden";
    return el(
      "div",
      { class: "card card-body mb-3 tk-devbar" },
      el(
        "div",
        { class: "d-flex flex-wrap gap-2 align-items-center" },
        el("span", { class: "fw-bold me-1" }, icon("fa-microchip"), "Gerät:"),
        connected && host.name ? el("span", {}, host.name) : null,
        connected ? null : el("button", { type: "button", class: "btn btn-sm btn-primary", onclick: () => (host.verbunden ? o.connect("host") : host.verbindenZeigen()) }, icon("fa-link"), "Verbinden"),
        el("span", { class: "badge " + (connected ? "text-bg-success" : "text-bg-secondary") }, text),
      ),
      ...deviceBarPanel(o, connected),
      !connected ? el("div", { class: "form-text" }, "Das Gerät verbindest du einmal im ThinkKira-Programm unter Start. Dieses Werkzeug nutzt die Verbindung dann automatisch.") : null,
    );
  }
  const hostInp = el("input", { type: "text", class: "form-control form-control-sm", placeholder: "Adresse im WLAN", value: o.host ?? "", "aria-label": "Adresse des Geräts im WLAN", inputmode: "url" });
  hostInp.addEventListener("input", () => o.onHost?.(hostInp.value));
  hostInp.addEventListener("keydown", (e) => e.key === "Enter" && o.connect("wlan"));
  // Bluetooth und USB gibt es nur in Chrome/Edge; sonst beim Klick erklären statt den Knopf zu verstecken
  const need = (api, kind) =>
    api in navigator ? () => o.connect(kind) : () => o.onError?.((kind === "ble" ? "Bluetooth" : "USB") + " geht nur in Chrome oder Edge am Computer. Alternativ per WLAN verbinden.");
  const text = connected ? o.status + (o.version ? " · ThinkKira " + o.version : "") : o.status === "getrennt" ? "nicht verbunden" : o.status;
  const kinds = o.kinds ?? ["serial", "ble", "wlan"];
  return el(
    "div",
    { class: "card card-body mb-3 tk-devbar" },
    el(
      "div",
      { class: "d-flex flex-wrap gap-2 align-items-center" },
      el("span", { class: "fw-bold me-1" }, icon("fa-microchip"), "Gerät:"),
      ...(connected || busy
        ? []
        : [
            kinds.includes("serial") ? el("button", { type: "button", class: "btn btn-sm btn-primary", onclick: need("serial", "serial") }, icon("fa-plug"), "USB") : null,
            kinds.includes("ble") ? el("button", { type: "button", class: "btn btn-sm btn-primary", onclick: need("bluetooth", "ble") }, icon("fa-broadcast-tower"), "Bluetooth") : null,
            kinds.includes("wlan")
              ? el("div", { class: "input-group input-group-sm w-auto" }, hostInp, el("button", { type: "button", class: "btn btn-primary", onclick: () => o.connect("wlan") }, icon("fa-wifi"), "WLAN"))
              : null,
          ]),
      connected || busy ? el("button", { type: "button", class: "btn btn-sm btn-outline-secondary", onclick: () => o.disconnect() }, icon("fa-times"), "Trennen") : null,
      el("span", { class: "badge " + (connected ? "text-bg-success" : "text-bg-secondary") }, text),
    ),
    ...deviceBarPanel(o, connected),
    !connected && o.hint ? el("div", { class: "form-text" }, o.hint) : null,
  );
}

// aufklappbarer Bereich unter der Leiste (gleich mit und ohne Programm)
function deviceBarPanel(o, connected) {
  const panel = (connected || o.panelOffline) && o.panel?.filter(Boolean).length ? o.panel.filter(Boolean) : null;
  const open = o.panelOpen !== false;
  return [
    panel
      ? el(
          "div",
          { class: "border-top mt-2 pt-1" },
          el(
            "button",
            {
              type: "button",
              class: "btn btn-link btn-sm p-0 text-decoration-none fw-bold d-flex align-items-center gap-1",
              style: "color:inherit",
              "aria-expanded": open ? "true" : "false",
              onclick: () => o.onPanel?.(!open),
            },
            icon("fa-exchange-alt"),
            o.panelTitle ?? "Mit dem Gerät",
            el("i", { class: "fas " + (open ? "fa-chevron-up" : "fa-chevron-down") + " small text-muted ms-1" }),
          ),
          open ? el("div", { class: "d-flex flex-wrap align-items-center" }, ...panel) : null,
        )
      : null
  ];
}

// Meldungen: auf allen Seiten gleich, unten rechts über allem (auch über der Karte). Fehler bleiben länger stehen.
let msgBox, msgTimer;
export function showMsg(text, bad = false) {
  if (!msgBox || !msgBox.isConnected) {
    msgBox = el("div", { class: "position-fixed bottom-0 end-0 p-3 tk-toast", style: "z-index:2000;max-width:min(32rem,100vw)", role: "status", "aria-live": "polite" });
    document.body.append(msgBox);
  }
  const close = el("button", { type: "button", class: "btn-close ms-2", "aria-label": "Schließen", onclick: () => msgBox.replaceChildren() });
  msgBox.replaceChildren(el("div", { class: "alert shadow py-2 mb-0 d-flex align-items-start " + (bad ? "alert-danger" : "alert-success") }, el("div", { class: "flex-grow-1" }, text), close));
  clearTimeout(msgTimer);
  msgTimer = setTimeout(() => msgBox.replaceChildren(), bad ? 15000 : 6000);
}

// App-Stil im ThinkKira-Programm: am Handy Kacheln, ein Tipp öffnet den Bereich (mit „Übersicht“ zurück);
// am PC (ab 900 px) Liste links, Inhalt rechts. Aussehen kommt vom Programm (CSS-Klassen tk-a-*).
// o = { pages, page, unread, go(id), content(), rerender() }; Ergebnis { box, detail } (detail = Handy zeigt einen Bereich)
let appUebersicht = true;
let appBreite = null;
export function appSeiten(o) {
  if (!appBreite) {
    appBreite = matchMedia("(min-width: 900px)");
    appBreite.addEventListener("change", () => o.rerender());
  }
  const ic = (n) => el("i", { class: "fas " + n, "aria-hidden": "true" });
  const badge = (pg) => (pg.id === "messages" && o.unread ? el("span", { class: "badge text-bg-danger" }, String(o.unread)) : "");
  const oeffne = (id) => {
    appUebersicht = false;
    o.go(id);
  };
  if (appBreite.matches) {
    const liste = el("nav", { class: "tk-a-liste" });
    for (const pg of o.pages)
      liste.append(el("button", { type: "button", class: "tk-a-eintrag" + (o.page === pg.id ? " aktiv" : ""), onclick: () => oeffne(pg.id) }, ic(pg.ic), el("span", {}, pg.title), badge(pg)));
    return { box: el("div", { class: "tk-a-pc" }, liste, el("div", { class: "tk-a-inhalt" }, o.content())), detail: false };
  }
  if (appUebersicht) {
    const kacheln = el("div", { class: "tk-a-kacheln" });
    for (const pg of o.pages) kacheln.append(el("button", { type: "button", class: "tk-a-kachel", onclick: () => oeffne(pg.id) }, ic(pg.ic), el("span", {}, pg.title), badge(pg)));
    return { box: kacheln, detail: false };
  }
  const titel = o.pages.find((p) => p.id === o.page)?.title ?? "";
  const zurueck = el(
    "button",
    {
      type: "button",
      class: "tk-a-zurueck",
      onclick: () => {
        appUebersicht = true;
        o.rerender();
        window.scrollTo(0, 0);
      },
    },
    ic("fa-chevron-left"),
    el("span", {}, "Übersicht"),
  );
  return { box: el("div", { class: "tk-a-detail" }, el("div", { class: "tk-a-kopf" }, zurueck, el("b", {}, titel)), o.content()), detail: true };
}

// Designer im App-Stil (nur im ThinkKira-Programm): Vorschau oben (Handy) bzw. rechts (PC) und immer sichtbar,
// darunter Chips für die Bereiche, es ist immer nur ein Bereich offen. karten = Bootstrap-Karten mit .card-header.
let appTeil = 0;
export function appTeile(karten, vorschau) {
  karten = karten.filter(Boolean);
  if (appTeil >= karten.length) appTeil = 0;
  const chips = el("div", { class: "tk-a-chips", role: "tablist" });
  const waehle = (i) => {
    appTeil = i;
    karten.forEach((k, j) => (k.hidden = j !== i));
    chips.querySelectorAll(".tk-a-chip").forEach((c, j) => {
      c.classList.toggle("aktiv", j === i);
      c.setAttribute("aria-selected", String(j === i));
    });
  };
  karten.forEach((k, i) => {
    const titel = k.querySelector(".card-header")?.textContent.trim() || String(i + 1);
    chips.append(el("button", { type: "button", role: "tab", class: "tk-a-chip", onclick: () => waehle(i) }, titel));
  });
  waehle(appTeil);
  return el("div", { class: "tk-a-designer" }, el("div", { class: "tk-a-vorschau" }, vorschau), el("div", { class: "tk-a-teile" }, chips, ...karten));
}
