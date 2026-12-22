// ThinkKira GAT Designer: Kira-Oberfläche des OLED (128×64) gestalten.
// Geht ohne Gerät (Entwurf bleibt im Browser, Export/Import als Datei). Mit Gerät per USB oder Bluetooth:
// Design laden und übertragen (Befehlskanal Port 287: „kget“, „kset|design=D|…“, ab Firmware 0.6.0).
// Einbau: <div id="tk-gat-designer"></div>
// SPDX-License-Identifier: GPL-3.0-only
import "./shim.js";
import { MeshDevice } from "@meshtastic/core";
import { TransportSerial } from "./serial.js";
import { kiraHost } from "./devicebar.js";
import { TransportWebBluetooth } from "@meshtastic/transport-web-bluetooth";
import { fuerAlleKnopf } from "./fueralle.js";
import { kiraBefehl } from "./speichern.js";
import { appTeile } from "./devicebar.js";

const KEY = "thinkkira-gat-design";
const PAGES = ["Start", "Nachrichten", "Knoten", "Navi", "Status", "Karte", "Wetter"];
const STATUS = 4;
const WIDGETS = {
  n: "Gerätename (groß)",
  c: "Uhrzeit und Datum (groß)",
  k: "Anzahl Knoten",
  m: "Anzahl Nachrichten",
  l: "Letzte Nachricht",
  s: "Letztes Signal",
  b: "Akku (Volt und %)",
  u: "Laufzeit",
  h: "Hinweis „Mitte = Ping“",
};
const BAR = { i: "Akku-Symbol", p: "Akku in %", m: "Nachrichten (N)", k: "Knoten (K)" }; // passt nicht alles neben den Titel, fällt K/N weg
const MAX_REPLIES = 10;
const MAX_REPLY_LEN = 24;
const MAX_REPLIES_TOTAL = 169; // Speicher im Gerät
const KIRA_PORT = 287;
const DEFAULT = {
  order: "0123546",
  pages: "0123456",
  start: "nkm",
  bar: "pik",
  replies: ["OK", "Ja", "Nein", "Bin unterwegs", "Komme gleich", "Alles gut", "Wo bist du?", "Brauche Hilfe"],
};

const style = document.createElement("style");
style.textContent = `.tk-designer .tk-screen{width:100%;max-width:384px;aspect-ratio:2/1;image-rendering:pixelated;background:#000;border-radius:.4rem;border:6px solid #222}
.tk-designer .tk-row{gap:.35rem}.tk-designer .tk-row .form-check{min-width:11rem}.tk-designer .tk-reply{max-width:22rem}.tk-designer .tk-sticky{position:sticky;top:1rem}`;
document.head.append(style);

// ---------- kleine Helfer ----------
function el(tag, attrs = {}, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs || {})) {
    if (v === null || v === undefined || v === false) continue;
    if (k.startsWith("on")) e.addEventListener(k.slice(2), v);
    else if (k === "value") e.value = v;
    else if (k === "checked") e.checked = !!v;
    else e.setAttribute(k, v === true ? "" : v);
  }
  for (const c of kids.flat()) if (c !== null && c !== undefined && c !== false) e.append(c);
  return e;
}
const icon = (n) => el("i", { class: "fas " + n + " me-1" });
const btn = (text, ic, kind, onclick, extra = {}) =>
  el("button", { type: "button", class: "btn btn-sm btn-" + kind, onclick, ...extra }, ic ? icon(ic) : null, text);
const copy = (o) => JSON.parse(JSON.stringify(o));

// ---------- Design: prüfen, Zeile fürs Gerät ----------
const clean = (t) => String(t ?? "").replace(/[|;\r\n]/g, "").trim().slice(0, MAX_REPLY_LEN);
const uniq = (s, allowed) => [...new Set(String(s ?? ""))].filter((c) => allowed.includes(c)).join("");

function normalize(x) {
  const d = copy(DEFAULT);
  if (!x || typeof x !== "object") return d;
  let order = uniq(x.order, "0123456");
  let pages = uniq(x.pages ?? d.pages, "0123456");
  if (order.length === 5 && !order.includes("5")) (order = order.replace("4", "54")), (pages += "5"); // Design von vor 0.7.0
  if (order.length === 6 && !order.includes("6")) (order += "6"), (pages += "6"); // Design von vor 0.9.3: Wetter-Seite dazu
  if (order.length === 7) d.order = order;
  d.pages = uniq(pages, "0123456");
  if (!d.pages.includes("4")) d.pages += "4";
  if (typeof x.start === "string") d.start = uniq(x.start, Object.keys(WIDGETS).join(""));
  if (typeof x.bar === "string") d.bar = uniq(x.bar, Object.keys(BAR).join(""));
  if (Array.isArray(x.replies)) d.replies = x.replies.map(clean).filter(Boolean).slice(0, MAX_REPLIES);
  return d;
}
const toLine = (d) => `D|${d.order}|${d.pages}|${d.start}|${d.bar}|${d.replies.map(clean).filter(Boolean).join(";")}`;
function fromLine(line) {
  const f = line.split("|");
  if (f[0] !== "D" || f.length < 6) return null;
  return normalize({ order: f[1], pages: f[2], start: f[3], bar: f[4], replies: f.slice(5).join("|").split(";") });
}

// ---------- Zustand ----------
let d = (() => {
  try {
    return normalize(JSON.parse(localStorage.getItem(KEY)));
  } catch {
    return copy(DEFAULT);
  }
})();
let previewPage = 0;
let previewQuick = false;
let root;
const dev = { device: null, transport: null, kind: "", status: "nicht verbunden", version: null, line: null, live: localStorage.getItem("tk-gat-live") !== "0", timer: null };

function changed() {
  localStorage.setItem(KEY, JSON.stringify(d));
  render();
  if (dev.device && dev.live) {
    clearTimeout(dev.timer);
    dev.timer = setTimeout(() => sendDesign(true), 800);
  }
}

// ---------- Gerät (Meshtastic-Protokoll, USB oder Bluetooth) ----------
let kbuf = {};
async function connect(kind) {
  if (kind === "usb" && !("serial" in navigator)) return msg("USB geht nur in Chrome oder Edge am Computer.", true);
  if (kind === "ble" && !("bluetooth" in navigator)) return msg("Bluetooth geht nur in Chrome oder Edge.", true);
  try {
    dev.status = "verbinde …";
    render();
    // "host": Verbindung des ThinkKira-Programms mitbenutzen
    const transport = kind === "host" ? await kiraHost().transport() : kind === "usb" ? await TransportSerial.create(115200) : await TransportWebBluetooth.create();
    const device = new MeshDevice(transport);
    const art = kind === "host" ? { serial: "USB", wlan: "WLAN", ble: "Bluetooth" }[kiraHost().art] || "Programm" : kind === "usb" ? "USB" : "Bluetooth";
    Object.assign(dev, { device, transport, kind: art });
    device.events.onDeviceStatus.subscribe((st) => {
      if (st === 7) {
        dev.status = "verbunden (" + dev.kind + ")";
        render();
        loadFromDevice(false);
      } else if (st === 2 && dev.device === device) {
        reset("getrennt");
      }
    });
    device.events.onMeshPacket.subscribe((p) => {
      const v = p.payloadVariant?.case === "decoded" ? p.payloadVariant.value : null;
      if (v && v.portnum === KIRA_PORT) onLine(new TextDecoder().decode(v.payload));
    });
    await device.configure();
  } catch (e) {
    reset("nicht verbunden");
    msg("Verbinden ging nicht: " + (e.message || e), true);
  }
}
function reset(status) {
  Object.assign(dev, { device: null, transport: null, version: null, line: null, status });
  render();
}
async function disconnect() {
  const { device, transport } = dev;
  reset("getrennt");
  try {
    device?.complete?.();
  } catch {}
  try {
    await transport?.disconnect?.();
  } catch {}
}

let pendingLoad = false;
function onLine(line) {
  if (line.startsWith("k|end|")) {
    dev.version = line.slice(6);
    const k = kbuf;
    kbuf = {};
    if (!k.order) return msg("Die Firmware auf dem Gerät kennt den Designer noch nicht (ab 0.6.0).", true);
    dev.line = `D|${k.order}|${k.pages}|${k.start}|${k.bar}|${k.replies ?? ""}`;
    if (pendingLoad) {
      pendingLoad = false;
      const x = fromLine(dev.line);
      if (x) {
        d = x;
        localStorage.setItem(KEY, JSON.stringify(d));
        msg("Design vom Gerät geladen.");
      }
    }
    render();
  } else if (line.startsWith("k|ok|design")) {
    dev.line = toLine(d);
    render();
  } else if (line.startsWith("k|")) {
    const i = line.indexOf("=");
    if (i > 2) kbuf[line.slice(2, i)] = line.slice(i + 1);
  } else if (line.startsWith("err|")) msg("Gerät: " + line.slice(4), true);
}

const send = (text) => kiraBefehl(dev.device, text); // true, sobald der Befehl beim Gerät ist

async function loadFromDevice(take = true) {
  pendingLoad = take;
  kbuf = {};
  await send("kget");
}

async function sendDesign(quiet = false) {
  if (!dev.device) return msg("Erst ein Gerät per USB oder Bluetooth verbinden.", true);
  const line = toLine(d);
  if (line.length > 215 || d.replies.map(clean).filter(Boolean).join(";").length > MAX_REPLIES_TOTAL)
    return msg(`Schnellantworten zu lang (zusammen höchstens ${MAX_REPLIES_TOTAL} Zeichen).`, true);
  if (!(await send("kset|design=" + line))) return msg("Nicht gespeichert: Das Gerät nimmt keine Daten an.", true);
  if (!quiet) msg("Design ans Gerät übertragen.");
}

// ---------- Datei ----------
function exportFile() {
  const blob = new Blob([JSON.stringify({ format: "thinkkira-gat-design", version: 3, ...d }, null, 2)], { type: "application/json" });
  const a = el("a", { href: URL.createObjectURL(blob), download: "thinkkira-gat-design.json" });
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 1000);
}
function importFile() {
  const inp = el("input", { type: "file", accept: ".json,application/json" });
  inp.addEventListener("change", async () => {
    try {
      const x = JSON.parse(await inp.files[0].text());
      if (x.format !== "thinkkira-gat-design") throw new Error("keine ThinkKiraGAT-Design-Datei");
      d = normalize(x);
      changed();
      msg("Design-Datei geladen.");
    } catch (e) {
      msg("Datei passt nicht: " + e.message, true);
    }
  });
  inp.click();
}

// ---------- Meldung ----------
let msgTimer;
function msg(text, bad = false) {
  const box = root.querySelector(".tk-msg");
  box.className = "tk-msg alert py-2 " + (bad ? "alert-danger" : "alert-success");
  box.textContent = text;
  box.hidden = false;
  clearTimeout(msgTimer);
  msgTimer = setTimeout(() => (box.hidden = true), bad ? 12000 : 5000);
}

// ---------- Vorschau 128×64 (wie die Firmware zeichnet) ----------
const SAMPLE = { name: "Kira GAT", nodes: 3, msgs: 2, volt: 3.92, pct: 78, last: { from: "Anna", text: "Bin gleich da" }, sig: "ANNA SNR 6.5" };

function seqOf() {
  const s = [...d.order].filter((c) => d.pages.includes(c)).map(Number);
  return s.length ? s : [STATUS];
}

function drawPreview(cv) {
  const S = 3;
  const g = cv.getContext("2d");
  cv.width = 128 * S;
  cv.height = 64 * S;
  g.scale(S, S);
  g.fillStyle = "#000";
  g.fillRect(0, 0, 128, 64);
  g.fillStyle = "#fff";
  g.strokeStyle = "#fff";
  g.lineWidth = 1;
  g.textBaseline = "top";
  const font = (px) => (g.font = `${px === 16 ? 15 : 10}px Arial, Helvetica, sans-serif`);
  const text = (x, y, t, align = "left") => {
    g.textAlign = align;
    g.fillText(t, x, y);
  };
  const inv = (y, h, t, right) => {
    g.fillRect(0, y, 128, h);
    g.fillStyle = "#000";
    text(2, y, t);
    if (right) text(128, y, right, "right");
    g.fillStyle = "#fff";
  };
  const seq = seqOf();
  const page = seq[Math.min(previewPage, seq.length - 1)];
  // Statuszeile
  const bar = (title) => {
    font(10);
    text(0, 0, title);
    const titleEnd = g.measureText(title).width + 4;
    let x = 128;
    if (d.bar.includes("i")) {
      g.strokeRect(x - 17.5, 2.5, 14, 7);
      g.fillRect(x - 3, 4, 2, 4);
      g.fillRect(x - 16, 4, Math.round((SAMPLE.pct * 11) / 100) + 1, 4);
      x -= 20;
    }
    for (const [c, t] of [
      ["p", SAMPLE.pct + "%"],
      ["m", "N" + SAMPLE.msgs],
      ["k", "K" + SAMPLE.nodes],
    ]) {
      if (!d.bar.includes(c)) continue;
      if (x - g.measureText(t).width < titleEnd) break; // wie das Gerät: nicht in den Titel schreiben
      text(x, 0, t, "right");
      x -= g.measureText(t).width + 4;
    }
    g.fillRect(0, 12, 128, 1);
    seq.forEach((p, i) => {
      const px = 64 - seq.length * 4 + i * 8 + 4;
      if (p === page) g.fillRect(px - 1, 61, 3, 3);
      else g.fillRect(px, 62, 1, 1);
    });
  };
  if (page === 0) {
    bar("ThinkKira GAT");
    let y = 14;
    for (const w of d.start) {
      if (y >= 54) break;
      if (w === "n" || w === "c") {
        font(16);
        text(64, y, w === "n" ? SAMPLE.name : "12:34  07.12.", "center");
        y += 18;
        continue;
      }
      font(10);
      const t = {
        k: "Knoten: " + SAMPLE.nodes,
        m: "Nachrichten: " + SAMPLE.msgs,
        l: SAMPLE.last.from + ": " + SAMPLE.last.text,
        s: SAMPLE.sig,
        b: `Akku: ${SAMPLE.volt.toFixed(2)} V  ${SAMPLE.pct}%`,
        u: "Laufzeit: 2h05m",
        h: "Mitte = Ping",
      }[w];
      text(64, y, t, "center");
      y += 12;
    }
  } else if (page === 1 && previewQuick) {
    bar("Antwort wählen");
    const list = [...d.replies, "Text schreiben ...", "« Zurück"].slice(0, 4);
    list.forEach((r, i) => (i === 0 ? inv(14 + i * 11, 11, r) : text(2, 14 + i * 11, r)));
  } else if (page === 1) {
    bar("Nachrichten");
    text(0, 13, SAMPLE.last.from + " (2m)");
    text(0, 23, SAMPLE.last.text);
    text(0, 35, "Ich (5m)");
    text(6, 45, d.replies[0] ?? "OK");
  } else if (page === 2) {
    bar("Knoten");
    [
      ["Anna", "6dB 2m"],
      ["Basis", "-3dB 9m"],
      ["Kira-77F0", "2H 14m"],
    ].forEach(([n, r], i) => (i === 0 ? inv(14, 12, n, r) : (text(0, 13 + i * 12, n), text(128, 13 + i * 12, r, "right"))));
  } else if (page === 3) {
    bar("Navi");
    g.beginPath();
    g.arc(22, 37, 20, 0, 2 * Math.PI);
    g.stroke();
    g.beginPath();
    g.moveTo(35, 24);
    g.lineTo(18, 33);
    g.lineTo(26, 41);
    g.closePath();
    g.fill();
    g.beginPath();
    g.moveTo(22, 37);
    g.lineTo(13, 46);
    g.stroke();
    text(22, 13, "N", "center");
    text(46, 13, "Anna");
    font(16);
    text(46, 25, "850 m");
    font(10);
    text(46, 44, "Norden oben");
  } else if (page === 6) {
    // Wetter (WeatherNow): Temperatur, Beschreibung, Wind, Regen der nächsten 2 Std.
    bar("Berlin");
    font(16);
    text(0, 13, "6°");
    font(10);
    text(127, 13, "Bedeckt", "right");
    text(127, 23, "gef. 3°  2/8°", "right");
    text(0, 33, "Wind 14 km/h  81%");
    text(127, 33, "14:05", "right");
    text(0, 43, "Regen in 25 Min");
    g.fillRect(4, 60, 120, 1);
    "000001234432100000000000".split("").forEach((c, i) => c > "0" && g.fillRect(4 + i * 5, 60 - Number(c), 4, Number(c)));
  } else if (page === 5) {
    // Karte: Straßen, Ortsname, eigene Position, Maßstab
    const line = (pts, w = 1) => {
      g.lineWidth = w;
      g.beginPath();
      pts.forEach(([x, y], i) => (i ? g.lineTo(x, y) : g.moveTo(x, y)));
      g.stroke();
    };
    line([[0, 50], [40, 40], [90, 36], [128, 20]], 2);
    line([[60, 13], [58, 30], [64, 38], [70, 64]]);
    line([[90, 36], [100, 50], [104, 64]]);
    line([[10, 13], [20, 28], [40, 40]]);
    g.lineWidth = 1;
    g.fillStyle = "#000";
    g.fillRect(84, 20, 34, 12);
    g.fillStyle = "#fff";
    text(101, 21, "Dorf", "center");
    g.fillStyle = "#000";
    g.beginPath();
    g.arc(64, 38, 4, 0, 2 * Math.PI);
    g.fill();
    g.fillStyle = "#fff";
    g.beginPath();
    g.arc(64, 38, 4, 0, 2 * Math.PI);
    g.stroke();
    g.fillRect(63, 37, 2, 2);
    g.fillStyle = "#000";
    g.fillRect(0, 0, 128, 13);
    g.fillRect(0, 56, 34, 8);
    g.fillStyle = "#fff";
    bar("Karte 75 m");
    line([[3, 61.5], [28, 61.5]]);
    line([[3.5, 58], [3.5, 64]]);
    line([[28.5, 58], [28.5, 64]]);
  } else {
    bar("Status");
    text(0, 13, "v0.7.0");
    text(127, 13, "Kira-Funk", "right");
    text(0, 24, "12:34  07.12.26");
    text(127, 24, "22 dBm", "right");
    text(0, 35, "Kanal 2%   TX 0%");
    text(127, 35, "GPS OK", "right");
    text(0, 46, "Akku 3.92 V");
    text(127, 46, "Lauf 2h 05m", "right");
  }
}

// ---------- Oberfläche ----------
function move(arr, i, dir) {
  const j = i + dir;
  if (j < 0 || j >= arr.length) return arr;
  [arr[i], arr[j]] = [arr[j], arr[i]];
  return arr;
}

function pagesCard() {
  const order = [...d.order];
  return el(
    "div",
    { class: "card mb-3" },
    el("div", { class: "card-header fw-bold" }, icon("fa-layer-group"), "Seiten"),
    el(
      "ul",
      { class: "list-group list-group-flush" },
      order.map((c, i) => {
        const p = Number(c);
        const on = d.pages.includes(c);
        return el(
          "li",
          { class: "list-group-item d-flex align-items-center tk-row" },
          el(
            "div",
            { class: "form-check form-switch mb-0 flex-grow-1" },
            el("input", {
              class: "form-check-input",
              type: "checkbox",
              id: "tk-p" + c,
              checked: on,
              disabled: p === STATUS,
              onchange: (e) => {
                d.pages = e.target.checked ? d.pages + c : d.pages.replace(c, "");
                changed();
              },
            }),
            el("label", { class: "form-check-label", for: "tk-p" + c }, PAGES[p], p === STATUS ? el("span", { class: "text-muted small ms-1" }, "(immer an)") : null),
          ),
          btn("", "fa-arrow-up", "outline-secondary", () => ((d.order = move(order, i, -1).join("")), changed()), { disabled: i === 0, title: "nach oben" }),
          btn("", "fa-arrow-down", "outline-secondary", () => ((d.order = move(order, i, 1).join("")), changed()), { disabled: i === order.length - 1, title: "nach unten" }),
        );
      }),
    ),
    el("div", { class: "card-footer small text-muted" }, "Steuerkreuz rechts/links und Tasten 1–5 folgen dieser Reihenfolge."),
  );
}

function startCard() {
  const chosen = [...d.start];
  const rest = Object.keys(WIDGETS).filter((c) => !chosen.includes(c));
  // wie die Firmware: neue Zeile nur, solange y < 54
  let y = 14,
    tooMany = false;
  for (const c of chosen) {
    if (y >= 54) tooMany = true;
    y += c === "n" ? 18 : 12;
  }
  return el(
    "div",
    { class: "card mb-3" },
    el("div", { class: "card-header fw-bold" }, icon("fa-house"), "Startseite"),
    el(
      "ul",
      { class: "list-group list-group-flush" },
      chosen.map((c, i) =>
        el(
          "li",
          { class: "list-group-item d-flex align-items-center tk-row" },
          el("span", { class: "flex-grow-1" }, WIDGETS[c]),
          btn("", "fa-arrow-up", "outline-secondary", () => ((d.start = move(chosen, i, -1).join("")), changed()), { disabled: i === 0, title: "nach oben" }),
          btn("", "fa-arrow-down", "outline-secondary", () => ((d.start = move(chosen, i, 1).join("")), changed()), { disabled: i === chosen.length - 1, title: "nach unten" }),
          btn("", "fa-xmark", "outline-danger", () => ((d.start = d.start.replace(c, "")), changed()), { title: "entfernen" }),
        ),
      ),
      chosen.length ? null : el("li", { class: "list-group-item text-muted" }, "Keine Bausteine."),
    ),
    el(
      "div",
      { class: "card-body" },
      rest.length
        ? el(
            "div",
            { class: "input-group input-group-sm" },
            el("select", { class: "form-select tk-add" }, rest.map((c) => el("option", { value: c }, WIDGETS[c]))),
            btn("Hinzufügen", "fa-plus", "primary", () => {
              d.start += root.querySelector(".tk-add").value;
              changed();
            }),
          )
        : null,
      tooMany ? el("div", { class: "form-text text-warning" }, icon("fa-triangle-exclamation"), "Nicht alles passt auf den Bildschirm, untere Bausteine fallen weg.") : null,
    ),
  );
}

function barCard() {
  return el(
    "div",
    { class: "card mb-3" },
    el("div", { class: "card-header fw-bold" }, icon("fa-grip-lines"), "Statuszeile"),
    el(
      "div",
      { class: "card-body d-flex flex-wrap tk-row" },
      Object.entries(BAR).map(([c, t]) =>
        el(
          "div",
          { class: "form-check" },
          el("input", {
            class: "form-check-input",
            type: "checkbox",
            id: "tk-b" + c,
            checked: d.bar.includes(c),
            onchange: (e) => {
              d.bar = e.target.checked ? d.bar + c : d.bar.replace(c, "");
              changed();
            },
          }),
          el("label", { class: "form-check-label", for: "tk-b" + c }, t),
        ),
      ),
    ),
  );
}

function repliesCard() {
  return el(
    "div",
    { class: "card mb-3" },
    el("div", { class: "card-header fw-bold" }, icon("fa-reply"), `Schnellantworten (max. ${MAX_REPLIES})`),
    el(
      "ul",
      { class: "list-group list-group-flush" },
      d.replies.map((r, i) =>
        el(
          "li",
          { class: "list-group-item d-flex align-items-center tk-row" },
          el("input", {
            class: "form-control form-control-sm tk-reply",
            maxlength: MAX_REPLY_LEN,
            value: r,
            "aria-label": "Schnellantwort " + (i + 1),
            onchange: (e) => {
              d.replies[i] = clean(e.target.value);
              d.replies = d.replies.filter(Boolean);
              changed();
            },
          }),
          btn("", "fa-arrow-up", "outline-secondary", () => (move(d.replies, i, -1), changed()), { disabled: i === 0, title: "nach oben" }),
          btn("", "fa-arrow-down", "outline-secondary", () => (move(d.replies, i, 1), changed()), { disabled: i === d.replies.length - 1, title: "nach unten" }),
          btn("", "fa-xmark", "outline-danger", () => (d.replies.splice(i, 1), changed()), { title: "entfernen" }),
        ),
      ),
    ),
    el(
      "div",
      { class: "card-body" },
      d.replies.length < MAX_REPLIES
        ? el(
            "div",
            { class: "input-group input-group-sm" },
            el("input", { class: "form-control tk-newreply", maxlength: MAX_REPLY_LEN, placeholder: "Neue Antwort", onkeydown: (e) => e.key === "Enter" && addReply() }),
            btn("Hinzufügen", "fa-plus", "primary", addReply),
          )
        : null,
      el("div", { class: "form-text" }, `Bis ${MAX_REPLY_LEN} Zeichen, ohne | und ;. Zusammen höchstens ${MAX_REPLIES_TOTAL} Zeichen (jetzt ${d.replies.join(";").length}).`),
    ),
  );
}
function addReply() {
  const t = clean(root.querySelector(".tk-newreply").value);
  if (!t) return;
  d.replies.push(t);
  changed();
}

// Im ThinkKira-Programm: Gerät ist dort zentral verbunden, hier automatisch mitverbinden
let hostVersuch = 0;
let hostHoert = false;
function hostFolgen() {
  const h = kiraHost();
  if (!h) return;
  if (!hostHoert) {
    hostHoert = true;
    h.beiAenderung((s) => {
      if (s.verbunden && !dev.device) connect("host");
      else if (!s.verbunden && dev.device) disconnect();
    });
  }
  if (h.verbunden && !dev.device && dev.status !== "verbinde …" && Date.now() - hostVersuch > 8000) {
    hostVersuch = Date.now();
    queueMicrotask(() => connect("host"));
  }
}

function deviceCard() {
  const on = !!dev.device;
  const host = kiraHost();
  hostFolgen();
  const same = on && dev.line === toLine(d);
  return el(
    "div",
    { class: "card card-body mb-3" },
    el(
      "div",
      { class: "d-flex flex-wrap gap-2 align-items-center" },
      el("span", { class: "fw-bold me-1" }, icon("fa-microchip"), "Gerät:"),
      host
        ? on
          ? (host.name ? el("span", {}, host.name) : null)
          : btn("Verbinden", "fa-link", "primary", () => (host.verbunden ? connect("host") : host.verbindenZeigen()))
        : on
          ? btn("Trennen", "fa-times", "outline-secondary", disconnect)
          : [btn("USB", "fa-plug", "primary", () => connect("usb")), btn("Bluetooth", "fa-bluetooth-b", "outline-primary", () => connect("ble"))],
      el("span", { class: "badge " + (on ? "text-bg-success" : "text-bg-secondary") }, dev.status + (dev.version ? " · ThinkKira GAT " + dev.version : "")),
      on && dev.line ? el("span", { class: "badge " + (same ? "text-bg-success" : "text-bg-warning") }, same ? "Gerät aktuell" : "Gerät weicht ab") : null,
    ),
    on
      ? el(
          "div",
          { class: "d-flex flex-wrap gap-2 align-items-center border-top mt-2 pt-2" },
          btn("Vom Gerät laden", "fa-download", "outline-primary", () => loadFromDevice(true)),
          btn("Aufs Gerät übertragen", "fa-upload", "primary", () => sendDesign()),
          // Im ThinkKira-Programm mit mehreren Geräten: gleiches Design an alle Geräte dieses Typs
          fuerAlleKnopf({
            was: "Design (Farben, Leisten, Schnellantworten)",
            gleicherTyp: true,
            klasse: "",
            hier: () => sendDesign(),
            senden: (dev2, kira) => {
              const line = toLine(d);
              if (line.length > 215) throw new Error("Schnellantworten zu lang.");
              return kira("kset|design=" + line);
            },
          }),
          btn("Gerät auf Standard", "fa-rotate-left", "outline-secondary", () => send("kset|design=" + toLine(DEFAULT)).then(() => loadFromDevice(true))),
          el(
            "div",
            { class: "form-check form-switch mb-0 ms-2" },
            el("input", {
              class: "form-check-input",
              type: "checkbox",
              id: "tk-live",
              checked: dev.live,
              onchange: (e) => {
                dev.live = e.target.checked;
                localStorage.setItem("tk-gat-live", dev.live ? "1" : "0");
              },
            }),
            el("label", { class: "form-check-label", for: "tk-live" }, "Änderungen sofort übertragen"),
          ),
        )
      : el("div", { class: "form-text" }, "Ohne Gerät: Entwurf bleibt im Browser gespeichert. USB und Bluetooth gehen in Chrome oder Edge."),
  );
}

function previewCard() {
  const seq = seqOf();
  if (previewPage >= seq.length) previewPage = 0;
  const cv = el("canvas", { class: "tk-screen d-block mx-auto", role: "img", "aria-label": "Vorschau des Bildschirms" });
  drawPreview(cv);
  const page = seq[previewPage];
  return el(
    "div",
    { class: "card mb-3 tk-sticky" },
    el("div", { class: "card-header fw-bold" }, icon("fa-display"), "Vorschau"),
    el(
      "div",
      { class: "card-body" },
      cv,
      el(
        "div",
        { class: "d-flex justify-content-center align-items-center gap-2 mt-3" },
        btn("", "fa-chevron-left", "outline-secondary", () => ((previewPage = (previewPage + seq.length - 1) % seq.length), (previewQuick = false), render()), { title: "vorige Seite" }),
        el("span", { class: "text-muted small" }, PAGES[page] + ` (${previewPage + 1}/${seq.length})`),
        btn("", "fa-chevron-right", "outline-secondary", () => ((previewPage = (previewPage + 1) % seq.length), (previewQuick = false), render()), { title: "nächste Seite" }),
      ),
      page === 1
        ? el(
            "div",
            { class: "form-check form-switch d-flex justify-content-center gap-2 mt-2" },
            el("input", { class: "form-check-input", type: "checkbox", id: "tk-q", checked: previewQuick, onchange: (e) => ((previewQuick = e.target.checked), render()) }),
            el("label", { class: "form-check-label small", for: "tk-q" }, "Schnellantwort zeigen"),
          )
        : null,
      el("div", { class: "form-text text-center" }, "Beispieldaten. Schrift am Gerät kann leicht abweichen."),
    ),
    el(
      "div",
      { class: "card-footer d-flex flex-wrap gap-2" },
      btn("Exportieren", "fa-file-export", "outline-primary", exportFile),
      btn("Importieren", "fa-file-import", "outline-primary", importFile),
      btn("Standard", "fa-rotate-left", "outline-secondary", () => ((d = copy(DEFAULT)), changed())),
    ),
  );
}

function render() {
  const focus = document.activeElement?.className?.includes?.("tk-newreply");
  root.replaceChildren(
    el("div", { class: "tk-msg alert py-2", hidden: true, role: "status", "aria-live": "polite" }),
    deviceCard(),
    window.ThinkKiraHost
      ? appTeile([pagesCard(), startCard(), barCard(), repliesCard()], previewCard())
      : el("div", { class: "row g-3" }, el("div", { class: "col-lg-7" }, pagesCard(), startCard(), barCard(), repliesCard()), el("div", { class: "col-lg-5" }, previewCard())),
  );
  if (focus) root.querySelector(".tk-newreply")?.focus();
}

root = document.getElementById("tk-gat-designer");
if (root) {
  root.classList.add("tk-designer");
  render();
}
