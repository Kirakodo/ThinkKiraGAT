// ThinkKira GAT Designer – Oberfläche fürs 128×64-OLED des GAT562 30S T9 entwerfen. Braucht kein Gerät.
// Seiten an/aus und Reihenfolge, Bausteine der Startseite, Schnellantworten (Tasten 1–9), Kopfzeile, Display-Farbe.
// Vorschau pixelgenau (128×64, einfarbig). Entwurf bleibt im Browser (localStorage), Export/Import als Design-Datei.
// Einbettung: <div id="tk-gat-designer"></div> + dieses Modul.
// SPDX-License-Identifier: GPL-3.0-only
import { el, icon, download } from "./ui.js";

const KEY = "thinkkira-gat-design";
const W = 128,
  H = 64,
  ZOOM = 4;

const PAGES = {
  start: "Startseite",
  nachricht: "Nachrichten",
  knoten: "Knotenliste",
  navi: "Navigation",
  sos: "SOS",
  sensor: "Sensor & Akku",
};
const BLOCKS = {
  name: "Gerätename",
  funk: "Funkband",
  knoten: "Knoten / neue Nachrichten",
  gps: "GPS-Empfang",
  temp: "Temperatur & Luftdruck",
  akku: "Akku in Volt",
  version: "Firmware-Version",
};
const COLORS = { weiss: ["Weiß", "#f2f6ff"], blau: ["Blau", "#5ec8ff"], gelbblau: ["Gelb/Blau (oben gelb)", "#5ec8ff"] };

const DEFAULT = {
  format: "thinkkira-gat-design",
  version: 1,
  name: "Kira",
  color: "weiss",
  headerInvert: true,
  clock24: true,
  screenOff: 60,
  pages: Object.keys(PAGES).map((id) => ({ id, on: true })),
  start: ["name", "funk", "knoten", "gps"].map((id) => ({ id, on: true })).concat(["temp", "akku", "version"].map((id) => ({ id, on: false }))),
  replies: ["Ok", "Bin unterwegs", "Komme gleich", "Alles gut", "Ruf mich an", "Wo bist du?", "Warte hier", "Brauche Hilfe", "Danke"],
};

const copy = (x) => JSON.parse(JSON.stringify(x));
let d,
  root,
  cur = 0;
const ui = {};

function load() {
  try {
    const s = JSON.parse(localStorage.getItem(KEY));
    return check(s) ? s : copy(DEFAULT);
  } catch {
    return copy(DEFAULT);
  }
}
// Fehlende Teile aus der Vorgabe ergänzen, Unbekanntes weglassen
function check(s) {
  if (!s || s.format !== "thinkkira-gat-design") return null;
  const out = copy(DEFAULT);
  for (const k of ["name", "color", "headerInvert", "clock24", "screenOff"]) if (k in s) out[k] = s[k];
  const merge = (list, all) => {
    const seen = new Set();
    const res = (Array.isArray(list) ? list : []).filter((x) => x && all[x.id] && !seen.has(x.id) && seen.add(x.id)).map((x) => ({ id: x.id, on: !!x.on }));
    for (const id of Object.keys(all)) if (!seen.has(id)) res.push({ id, on: false });
    return res;
  };
  out.pages = merge(s.pages, PAGES);
  out.start = merge(s.start, BLOCKS);
  if (Array.isArray(s.replies)) out.replies = Array.from({ length: 9 }, (_, i) => String(s.replies[i] ?? "").slice(0, 40));
  out.name = String(out.name).slice(0, 12);
  if (!COLORS[out.color]) out.color = "weiss";
  return out;
}
function save() {
  localStorage.setItem(KEY, JSON.stringify(d));
}
const visiblePages = () => d.pages.filter((p) => p.on);

// ---------- Vorschau (128×64, einfarbig) ----------
function drawPage(ctx, id) {
  ctx.fillStyle = "#000";
  ctx.fillRect(0, 0, W, H);
  ctx.fillStyle = "#fff";
  ctx.textBaseline = "top";
  const font = (px, bold = false) => (ctx.font = `${bold ? "bold " : ""}${px}px Arial, Helvetica, sans-serif`);
  const text = (t, x, y, px = 10, bold = false, align = "left") => {
    font(px, bold);
    ctx.textAlign = align;
    ctx.fillText(t, x, y);
  };
  // Kopfzeile: Uhrzeit, Seitenpunkte, Akku
  const time = d.clock24 ? "12:45" : "12:45p";
  if (d.headerInvert) {
    ctx.fillRect(0, 0, W, 12);
    ctx.fillStyle = "#000";
  }
  text(time, 2, 1, 10, true);
  const vis = visiblePages();
  const idx = vis.findIndex((p) => p.id === id);
  const dotsX = 64 - vis.length * 3;
  vis.forEach((_, i) => (i === idx ? ctx.fillRect(dotsX + i * 6, 4, 4, 4) : ctx.strokeRect(dotsX + i * 6 + 0.5, 4.5, 3, 3)));
  // Akku-Symbol
  ctx.strokeStyle = ctx.fillStyle;
  ctx.strokeRect(108.5, 2.5, 15, 7);
  ctx.fillRect(124, 4, 2, 4);
  ctx.fillRect(110, 4, 9, 4);
  ctx.fillStyle = "#fff";
  ctx.strokeStyle = "#fff";
  if (!d.headerInvert) ctx.fillRect(0, 12, W, 1);

  const y0 = 15,
    lh = 12;
  if (id === "start") {
    const lines = {
      name: `${d.name || "Kira"}  ThinkKira`,
      funk: "Funk: EU868  LongFast",
      knoten: "Knoten: 4   Neu: 1",
      gps: "GPS: 7 Sat  ±4 m",
      temp: "18,4 °C   1013 hPa",
      akku: "Akku: 3,98 V  78 %",
      version: "Version 0.1.0",
    };
    d.start
      .filter((b) => b.on)
      .slice(0, 4)
      .forEach((b, i) => text(lines[b.id], 2, y0 + i * lh, 10));
  } else if (id === "nachricht") {
    text("An: Alle", 2, y0, 10, true);
    text("Treffen am Parkpl", 2, y0 + lh, 10);
    ctx.fillRect(92, y0 + lh, 1, 10);
    ctx.fillRect(0, 51, W, 1);
    text("2: a b c  A B C", 2, 53, 10);
  } else if (id === "knoten") {
    [
      ["Anna", "1,2 km", "-87"],
      ["Bert", "350 m", "-71"],
      ["Repeater", "4,8 km", "-112"],
      ["Kai", "?", "-95"],
    ].forEach(([n, e, r], i) => {
      if (i === 0) {
        ctx.fillRect(0, y0 + i * lh - 1, W, lh);
        ctx.fillStyle = "#000";
      }
      text(n, 2, y0 + i * lh, 10);
      text(e, 86, y0 + i * lh, 10, false, "right");
      text(r, 126, y0 + i * lh, 10, false, "right");
      ctx.fillStyle = "#fff";
    });
  } else if (id === "navi") {
    // Kompass-Kreis mit Pfeil
    ctx.beginPath();
    ctx.arc(30, 38, 22, 0, Math.PI * 2);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(30 + 16, 38 - 12);
    ctx.lineTo(30 - 6, 38 + 2);
    ctx.lineTo(30 + 2, 38 + 6);
    ctx.closePath();
    ctx.fill();
    text("N", 30, 14, 8, true, "center");
    text("Anna", 60, y0, 10, true);
    text("1,2 km", 60, y0 + 14, 16, true);
    text("NO 52°", 60, y0 + 34, 10);
  } else if (id === "sos") {
    text("SOS", 64, 16, 24, true, "center");
    text("Notruf an alle", 64, 42, 10, false, "center");
    text("OK lang = senden", 64, 53, 9, false, "center");
  } else if (id === "sensor") {
    text("Temp:  18,4 °C", 2, y0, 10);
    text("Druck: 1013 hPa", 2, y0 + lh, 10);
    text("Akku:  3,98 V  78 %", 2, y0 + 2 * lh, 10);
    text("Laufzeit: ~4 Tage", 2, y0 + 3 * lh, 10);
  }
}

// Auf 1 Bit runden (wie das echte OLED) und vergrößert mit Display-Farbe zeichnen
function renderPreview() {
  const vis = visiblePages();
  if (!vis.length) {
    ui.title.textContent = "keine Seite an";
    ui.big.getContext("2d").clearRect(0, 0, W * ZOOM, H * ZOOM);
    return;
  }
  cur = Math.max(0, Math.min(cur, vis.length - 1));
  const id = vis[cur].id;
  ui.title.textContent = `${cur + 1}/${vis.length}: ${PAGES[id]}`;
  const off = document.createElement("canvas");
  off.width = W;
  off.height = H;
  const ctx = off.getContext("2d");
  drawPage(ctx, id);
  const px = ctx.getImageData(0, 0, W, H).data;
  const big = ui.big.getContext("2d");
  big.fillStyle = "#05070a";
  big.fillRect(0, 0, W * ZOOM, H * ZOOM);
  const on = COLORS[d.color][1];
  for (let y = 0; y < H; y++) {
    big.fillStyle = d.color === "gelbblau" && y < 16 ? "#ffd84a" : on;
    for (let x = 0; x < W; x++) if (px[(y * W + x) * 4] > 110) big.fillRect(x * ZOOM, y * ZOOM, ZOOM - 1, ZOOM - 1);
  }
}

// ---------- Bedienfeld ----------
function orderList(list, names, onChange) {
  return el(
    "ul",
    { class: "list-group" },
    ...list.map((item, i) =>
      el(
        "li",
        { class: "list-group-item d-flex align-items-center gap-2 py-1" },
        el("input", {
          class: "form-check-input m-0",
          type: "checkbox",
          checked: item.on,
          onchange: (e) => {
            item.on = e.target.checked;
            onChange();
          },
        }),
        el("span", { class: "flex-grow-1" + (item.on ? "" : " text-muted") }, names[item.id]),
        el(
          "button",
          { type: "button", class: "btn btn-sm btn-outline-secondary", title: "nach oben", disabled: i === 0, onclick: () => (list.splice(i - 1, 0, list.splice(i, 1)[0]), onChange()) },
          icon("arrow-up", "me-0"),
        ),
        el(
          "button",
          { type: "button", class: "btn btn-sm btn-outline-secondary", title: "nach unten", disabled: i === list.length - 1, onclick: () => (list.splice(i + 1, 0, list.splice(i, 1)[0]), onChange()) },
          icon("arrow-down", "me-0"),
        ),
      ),
    ),
  );
}
const field = (title, ...kids) => el("fieldset", { class: "border rounded p-3 mb-3" }, el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, title), ...kids);

function changed() {
  save();
  render();
}

function render() {
  const left = el(
    "div",
    { class: "col-lg-6" },
    field(
      "Allgemein",
      el(
        "div",
        { class: "row g-2" },
        el(
          "div",
          { class: "col-sm-6" },
          el("label", { class: "form-label small mb-0" }, "Gerätename (Startseite)"),
          el("input", { class: "form-control form-control-sm", maxlength: 12, value: d.name, onchange: (e) => ((d.name = e.target.value), changed()) }),
        ),
        el(
          "div",
          { class: "col-sm-6" },
          el("label", { class: "form-label small mb-0" }, "Display-Farbe (nur Vorschau)"),
          el("select", { class: "form-select form-select-sm", onchange: (e) => ((d.color = e.target.value), changed()) }, ...Object.entries(COLORS).map(([k, [n]]) => el("option", { value: k, selected: d.color === k }, n))),
        ),
        el(
          "div",
          { class: "col-sm-6" },
          el("label", { class: "form-label small mb-0" }, "Display aus nach (Sekunden, 0 = nie)"),
          el("input", { class: "form-control form-control-sm", type: "number", min: 0, max: 3600, value: d.screenOff, onchange: (e) => ((d.screenOff = Math.max(0, Math.min(3600, +e.target.value || 0))), changed()) }),
        ),
        el(
          "div",
          { class: "col-sm-6 d-flex flex-column justify-content-end" },
          el("div", { class: "form-check" }, el("input", { class: "form-check-input", type: "checkbox", id: "tkg-inv", checked: d.headerInvert, onchange: (e) => ((d.headerInvert = e.target.checked), changed()) }), el("label", { class: "form-check-label", for: "tkg-inv" }, "Kopfzeile hell hinterlegt")),
          el("div", { class: "form-check" }, el("input", { class: "form-check-input", type: "checkbox", id: "tkg-24", checked: d.clock24, onchange: (e) => ((d.clock24 = e.target.checked), changed()) }), el("label", { class: "form-check-label", for: "tkg-24" }, "24-Stunden-Uhr")),
        ),
      ),
    ),
    field("Seiten (Reihenfolge mit ◄ ►)", orderList(d.pages, PAGES, changed)),
    field("Startseite: Bausteine (höchstens 4 passen drauf)", orderList(d.start, BLOCKS, changed)),
    field(
      "Schnellantworten (Taste 1–9 im Nachrichtenfeld lang halten)",
      ...d.replies.map((r, i) =>
        el(
          "div",
          { class: "input-group input-group-sm mb-1" },
          el("span", { class: "input-group-text", style: { width: "2.2rem" } }, String(i + 1)),
          el("input", { class: "form-control", maxlength: 40, value: r, onchange: (e) => ((d.replies[i] = e.target.value), save()) }),
        ),
      ),
    ),
  );

  ui.big = el("canvas", { width: W * ZOOM, height: H * ZOOM, class: "border rounded", style: { maxWidth: "100%", imageRendering: "pixelated", background: "#05070a" } });
  ui.title = el("div", { class: "fw-bold mb-2" });
  const nav = (step) => () => {
    const n = visiblePages().length || 1;
    cur = (cur + step + n) % n;
    renderPreview();
  };
  const right = el(
    "div",
    { class: "col-lg-6" },
    el(
      "div",
      { class: "position-sticky", style: { top: "1rem" } },
      field(
        "Vorschau 128×64",
        ui.title,
        el("div", { class: "p-3 rounded", style: { background: "#2b2f36", display: "inline-block", maxWidth: "100%" } }, ui.big),
        el(
          "div",
          { class: "mt-2" },
          el("button", { type: "button", class: "btn btn-sm btn-outline-secondary me-2", onclick: nav(-1) }, icon("caret-left"), "Seite"),
          el("button", { type: "button", class: "btn btn-sm btn-outline-secondary", onclick: nav(1) }, "Seite", icon("caret-right", "ms-1")),
        ),
        el("div", { class: "form-text" }, "Beispielwerte. Echte Schrift und Abstände können am Gerät leicht abweichen."),
      ),
      field(
        "Design-Datei",
        el("button", { type: "button", class: "btn btn-sm btn-primary me-2 mb-2", onclick: exportDesign }, icon("file-download"), "Exportieren"),
        el("button", { type: "button", class: "btn btn-sm btn-outline-secondary me-2 mb-2", onclick: importDesign }, icon("file-upload"), "Importieren"),
        el(
          "button",
          {
            type: "button",
            class: "btn btn-sm btn-outline-danger mb-2",
            onclick: () => {
              if (confirm("Entwurf auf Vorgabe zurücksetzen?")) {
                d = copy(DEFAULT);
                cur = 0;
                changed();
              }
            },
          },
          icon("undo"),
          "Zurücksetzen",
        ),
        el("div", { class: "form-text" }, "Der Entwurf bleibt in diesem Browser gespeichert. Übertragen aufs Gerät kommt mit einer späteren Firmware-Version (Bluetooth/USB)."),
      ),
    ),
  );
  root.replaceChildren(el("div", { class: "row g-3" }, left, right));
  renderPreview();
}

function exportDesign() {
  download(JSON.stringify(d, null, 1), "thinkkira-gat-design.json", "application/json");
}
function importDesign() {
  const inp = el("input", { type: "file", accept: ".json,application/json" });
  inp.onchange = async () => {
    try {
      const s = check(JSON.parse(await inp.files[0].text()));
      if (!s) throw new Error("keine ThinkKira-GAT-Design-Datei");
      d = s;
      cur = 0;
      changed();
    } catch (e) {
      alert("Import fehlgeschlagen: " + e.message);
    }
  };
  inp.click();
}

function start() {
  root = document.getElementById("tk-gat-designer");
  if (!root || root.dataset.tkStarted) return;
  root.dataset.tkStarted = "1";
  d = load();
  render();
}
if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start);
else start();
