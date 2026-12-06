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
export function deviceBar(o) {
  const { connected, busy } = o;
  const hostInp = el("input", { type: "text", class: "form-control form-control-sm", placeholder: "Adresse im WLAN", value: o.host ?? "", "aria-label": "Adresse des Geräts im WLAN", inputmode: "url" });
  hostInp.addEventListener("input", () => o.onHost?.(hostInp.value));
  hostInp.addEventListener("keydown", (e) => e.key === "Enter" && o.connect("wlan"));
  // Bluetooth und USB gibt es nur in Chrome/Edge; sonst beim Klick erklären statt den Knopf zu verstecken
  const need = (api, kind) =>
    api in navigator ? () => o.connect(kind) : () => o.onError?.((kind === "ble" ? "Bluetooth" : "USB") + " geht nur in Chrome oder Edge am Computer. Alternativ per WLAN verbinden.");
  const text = connected ? o.status + (o.version ? " · ThinkKira " + o.version : "") : o.status === "getrennt" ? "nicht verbunden" : o.status;
  const panel = (connected || o.panelOffline) && o.panel?.filter(Boolean).length ? o.panel.filter(Boolean) : null;
  const open = o.panelOpen !== false;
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
      : null,
    !connected && o.hint ? el("div", { class: "form-text" }, o.hint) : null,
  );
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
