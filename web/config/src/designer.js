// ThinkKira GAT Designer – Bildschirme der aktuellen Firmware (0.1.x, Meshtastic-OLED-Oberfläche) auf dem
// 128×64-OLED des GAT562 30S T9 ansehen und einstellen. Braucht kein Gerät.
// Alle Einstellungen gibt es so auch in der Firmware (Meshtastic-Display-Einstellungen, Seiten ein/aus, Schnellantworten).
// Ergebnis: Design-Datei (JSON) und fertige Meshtastic-CLI-Befehle zum Übertragen per USB.
// Einbettung: <div id="tk-gat-designer"></div> + dieses Modul.
// SPDX-License-Identifier: GPL-3.0-only
import { el, icon, download } from "./ui.js";

const KEY = "thinkkira-gat-design";
const W = 128,
  H = 64,
  ZOOM = 4;

// Seiten in der Reihenfolge, in der die Firmware sie zeigt (fest). hide = am Gerät ausblendbar.
const PAGES = [
  { id: "home", name: "Start (Home)", hide: true },
  { id: "messages", name: "Nachrichten", hide: false },
  { id: "nodes", name: "Knotenliste (wechselt: zuletzt gehört / Hops+Signal / Entfernung)", hide: true },
  { id: "location", name: "Richtung & Entfernung (oder Radar)", hide: true },
  { id: "gps", name: "Position (GPS)", hide: true },
  { id: "lora", name: "Funk (LoRa)", hide: true },
  { id: "system", name: "System", hide: true },
  { id: "clock", name: "Uhr", hide: true },
  { id: "favorites", name: "Favoriten (eine Seite je Favorit)", hide: true },
  { id: "waypoint", name: "Wegpunkt (nur wenn einer empfangen wurde)", hide: false },
];
// Bildschirme außerhalb der Seitenfolge
const EXTRA = [
  { id: "boot", name: "Startbild" },
  { id: "compose", name: "Nachricht schreiben (T9)" },
  { id: "canned", name: "Schnellantworten" },
  { id: "menu", name: "Menü" },
  { id: "banner", name: "Neue Nachricht (Hinweis)" },
  { id: "pin", name: "Bluetooth-Kopplung (PIN)" },
];
const COLORS = { weiss: ["Weiß", "#f2f6ff"], blau: ["Blau", "#5ec8ff"], gelbblau: ["Gelb/Blau (oben gelb)", "#5ec8ff"] };

const DEFAULT = {
  format: "thinkkira-gat-design",
  version: 2,
  longName: "Kira GAT",
  shortName: "KIRA",
  color: "weiss",
  hidden: [], // ausgeblendete Seiten
  screenOn: 60,
  carousel: 0,
  use12h: false,
  headingBold: false,
  inverted: false,
  flip: false,
  imperial: false,
  northTop: true,
  longNames: false,
  bubbles: false,
  radar: false,
  analogClock: false,
  replies: ["Ok", "Bin unterwegs", "Komme gleich", "Alles gut", "Ruf mich an", "Wo bist du?", "Warte hier", "Brauche Hilfe", "Danke"],
};
const BOOLS = ["use12h", "headingBold", "inverted", "flip", "imperial", "northTop", "longNames", "bubbles", "radar", "analogClock"];

const copy = (x) => JSON.parse(JSON.stringify(x));
let d,
  root,
  sel = "home";
const ui = {};

function check(s) {
  if (!s || s.format !== "thinkkira-gat-design") return null;
  const out = copy(DEFAULT);
  for (const k of BOOLS) if (k in s) out[k] = !!s[k];
  for (const k of ["screenOn", "carousel"]) if (k in s) out[k] = Math.max(0, Math.min(3600, +s[k] || 0));
  if (typeof s.longName === "string") out.longName = s.longName.slice(0, 39);
  else if (typeof s.name === "string") out.longName = s.name.slice(0, 39); // Design-Datei Version 1
  if (typeof s.shortName === "string") out.shortName = s.shortName.slice(0, 4);
  if (COLORS[s.color]) out.color = s.color;
  if (Array.isArray(s.hidden)) out.hidden = s.hidden.filter((id) => PAGES.some((p) => p.id === id && p.hide));
  else if (Array.isArray(s.pages)) out.hidden = []; // Version 1 hatte eigene Seiten: alle wieder an
  if (Array.isArray(s.replies)) out.replies = s.replies.map((r) => String(r ?? "").replace(/\|/g, "/").slice(0, 40)).filter(Boolean).slice(0, 20);
  return out;
}
function load() {
  try {
    return check(JSON.parse(localStorage.getItem(KEY))) || copy(DEFAULT);
  } catch {
    return copy(DEFAULT);
  }
}
const save = () => localStorage.setItem(KEY, JSON.stringify(d));
const shown = (id) => !d.hidden.includes(id);
const rotation = () => PAGES.filter((p) => shown(p.id) && p.id !== "waypoint");

// ---------- Zeichnen (wie Meshtastic: Kopfzeile + Zeilen in ArialMT 10) ----------
function painter(ctx) {
  const fg = "#fff",
    bg = "#000";
  const font = (px, bold) => (ctx.font = `${bold ? "bold " : ""}${px}px Arial, Helvetica, sans-serif`);
  const P = {
    fg,
    bg,
    text(t, x, y, { px = 10, bold = false, align = "left", color = fg } = {}) {
      font(px, bold);
      ctx.fillStyle = color;
      ctx.textAlign = align;
      ctx.textBaseline = "top";
      ctx.fillText(t, x, y);
      if (bold && px <= 10) ctx.fillText(t, x + 1, y); // Pseudo-Fett wie die Firmware
    },
    width(t, px = 10) {
      font(px);
      return ctx.measureText(t).width;
    },
    rect(x, y, w, h, color = fg) {
      ctx.fillStyle = color;
      ctx.fillRect(x, y, w, h);
    },
    frame(x, y, w, h, color = fg) {
      ctx.strokeStyle = color;
      ctx.lineWidth = 1;
      ctx.strokeRect(x + 0.5, y + 0.5, w - 1, h - 1);
    },
    line(x1, y1, x2, y2, color = fg) {
      ctx.strokeStyle = color;
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(x1 + 0.5, y1 + 0.5);
      ctx.lineTo(x2 + 0.5, y2 + 0.5);
      ctx.stroke();
    },
    circle(x, y, r, fill = false, color = fg) {
      ctx.beginPath();
      ctx.arc(x, y, r, 0, Math.PI * 2);
      if (fill) {
        ctx.fillStyle = color;
        ctx.fill();
      } else {
        ctx.strokeStyle = color;
        ctx.stroke();
      }
    },
    poly(pts, color = fg) {
      ctx.fillStyle = color;
      ctx.beginPath();
      pts.forEach(([x, y], i) => (i ? ctx.lineTo(x, y) : ctx.moveTo(x, y)));
      ctx.closePath();
      ctx.fill();
    },
  };
  return P;
}
const LINE = [13, 24, 35, 46, 55]; // Zeilen unter der Kopfzeile (Schrift 10 px)

function header(P, title, { mail = false } = {}) {
  const inv = !d.inverted; // Firmware: hell hinterlegt, außer Anzeige-Modus „invertiert“
  const tc = inv ? P.bg : P.fg;
  if (inv) P.rect(0, 0, W, 12);
  else P.line(0, 12, W - 1, 12);
  // Akku links
  P.frame(2, 2, 13, 8, tc);
  P.rect(15, 4, 2, 4, tc);
  P.rect(4, 4, 7, 4, tc);
  if (title) P.text(title, 64, 0, { align: "center", bold: d.headingBold, color: tc });
  const t = d.use12h ? "12:45p" : "12:45";
  P.text(t, mail ? 112 : 126, 0, { align: "right", color: tc });
  if (mail) {
    P.frame(114, 2, 12, 8, tc);
    P.line(114, 2, 119, 6, tc);
    P.line(125, 2, 120, 6, tc);
  }
}

const dist = (m) => (d.imperial ? (m >= 1609 ? (m / 1609).toFixed(1) + "mi" : Math.round(m * 3.281) + "ft") : m >= 1000 ? (m / 1000).toFixed(1) + "km" : m + "m");
const nodeName = (long, short) => (d.longNames ? long : short);

function drawScreen(ctx, id, step = 0) {
  const P = painter(ctx);
  P.rect(0, 0, W, H, P.bg);
  switch (id) {
    case "home": {
      header(P, d.headingBold ? "Home" : "", { mail: true });
      P.text("3/5 online", 2, LINE[0]);
      P.text("2h 14m", 126, LINE[0], { align: "right" });
      P.text("⌖ 7 Sat", 2, LINE[1]);
      P.text("ChUtil 12%", 64, LINE[2], { align: "center" });
      P.text(d.longName || "Kira GAT", 2, LINE[3]);
      P.text("3.98V", 126, LINE[3], { align: "right" });
      break;
    }
    case "messages": {
      header(P, "#LongFast", { mail: true });
      if (d.bubbles) {
        P.frame(2, 14, 92, 13);
        P.text("Anna: Treffen 18h?", 5, 15);
        P.frame(36, 30, 90, 13);
        P.text("Ok, bin da", 123, 31, { align: "right" });
      } else {
        P.text(`${nodeName("Anna Berg", "ANNA")} 3m`, 2, LINE[0], { bold: true });
        P.text("Treffen um 18 Uhr am", 2, LINE[1]);
        P.text("Parkplatz?", 2, LINE[2]);
        P.text(`${d.shortName || "KIRA"}: Ok, bin da`, 2, LINE[3]);
      }
      break;
    }
    case "nodes": {
      const titles = ["Last Heard", "Hops/Sig", "Distance"];
      const mode = step % 3;
      header(P, titles[mode]);
      const rows = [
        ["ANNA", "Anna Berg", "1m", "1 ▂▄▆", 1200],
        ["BERT", "Bert K.", "4m", "0 ▂▄▆█", 350],
        ["RPT1", "Repeater Nord", "12m", "2 ▂", 4800],
        ["KAI", "Kai", "1h", "3 ▂▄", 0],
      ];
      rows.forEach(([s, l, t, h, m], i) => {
        const y = LINE[i] - 1;
        P.text(nodeName(l, s), 2, y);
        P.text(mode === 0 ? t : mode === 1 ? h : m ? dist(m) : "?", 126, y, { align: "right" });
      });
      break;
    }
    case "location": {
      if (d.radar) {
        header(P, "Radar");
        P.circle(64, 38, 24);
        P.circle(64, 38, 12);
        P.line(64, 14, 64, 62);
        P.line(40, 38, 88, 38);
        P.text("N", 64, 13, { px: 8, align: "center" });
        P.circle(76, 30, 2, true);
        P.circle(56, 48, 2, true);
        P.circle(64, 38, 1, true);
        P.text("4.8km", 126, 52, { align: "right", px: 9 });
      } else {
        header(P, "Bearings");
        [
          ["ANNA", "Anna Berg", 1200, 40],
          ["BERT", "Bert K.", 350, 200],
          ["RPT1", "Repeater Nord", 4800, 320],
        ].forEach(([s, l, m, deg], i) => {
          const y = LINE[i];
          P.text(nodeName(l, s), 2, y - 1);
          P.text(dist(m), 104, y - 1, { align: "right" });
          const a = ((deg - 90) * Math.PI) / 180,
            cx = 117,
            cy = y + 5;
          P.poly([
            [cx + Math.cos(a) * 5, cy + Math.sin(a) * 5],
            [cx + Math.cos(a + 2.5) * 4, cy + Math.sin(a + 2.5) * 4],
            [cx + Math.cos(a - 2.5) * 4, cy + Math.sin(a - 2.5) * 4],
          ]);
        });
      }
      break;
    }
    case "gps": {
      header(P, "Position");
      P.text("⌖ 7 Sat  ±4m", 2, LINE[0]);
      P.text(d.imperial ? "Alt: 112ft" : "Alt: 34m", 2, LINE[1]);
      P.text("52.39125, 13.06402", 2, LINE[2]);
      P.text("vor 12 s", 2, LINE[3]);
      // kleiner Kompass rechts
      P.circle(110, 36, 14);
      P.text("N", 110, d.northTop ? 22 : 40, { px: 8, align: "center" });
      P.poly([
        [110, 25],
        [106, 38],
        [114, 38],
      ]);
      break;
    }
    case "lora": {
      header(P, "LoRa");
      P.text(`${d.longNames ? d.longName : d.shortName}  BLE: a3f1`, 2, LINE[0]);
      P.text("Role: Client", 2, LINE[1]);
      P.text("EU_868/LongFast", 2, LINE[2]);
      P.text("869.525MHz", 2, LINE[3]);
      P.text("ChUtil", 2, LINE[4] - 2);
      P.frame(36, LINE[4], 60, 7);
      P.rect(38, LINE[4] + 2, 8, 3);
      P.text("12%", 126, LINE[4] - 2, { align: "right" });
      break;
    }
    case "system": {
      header(P, "System");
      [
        ["Heap", " 38%"],
        ["Flash", " 61%"],
        ["Akku", "3.98V"],
        ["Uptime", "2h 14m"],
      ].forEach(([k, v], i) => {
        P.text(k, 2, LINE[i]);
        P.text(v, 126, LINE[i], { align: "right" });
      });
      P.text("ThinkKira 0.1.0", 64, LINE[4] - 1, { align: "center", px: 9 });
      break;
    }
    case "clock": {
      header(P, "");
      const t = d.use12h ? "12:45" : "12:45";
      if (d.analogClock) {
        P.circle(64, 38, 24);
        for (let i = 0; i < 12; i++) {
          const a = (i * Math.PI) / 6;
          P.line(64 + Math.cos(a) * 21, 38 + Math.sin(a) * 21, 64 + Math.cos(a) * 24, 38 + Math.sin(a) * 24);
        }
        P.line(64, 38, 64 + Math.cos(-1.05) * 13, 38 + Math.sin(-1.05) * 13);
        P.line(64, 38, 64, 38 + 20);
      } else {
        P.text(t, 64, 18, { px: 30, bold: true, align: "center" });
        if (d.use12h) P.text("PM", 120, 40, { align: "right" });
        P.text("Sa, 06.12.2026", 64, 52, { align: "center" });
      }
      break;
    }
    case "favorites": {
      header(P, nodeName("Anna Berg", "ANNA"));
      P.text("Signal: gut  1 Hop", 2, LINE[0]);
      P.text("Gehört: vor 1m", 2, LINE[1]);
      P.text(`Entf.: ${dist(1200)}`, 2, LINE[2]);
      P.text("Akku: 64%", 2, LINE[3]);
      P.circle(110, 36, 13);
      P.poly([
        [118, 28],
        [106, 36],
        [111, 40],
      ]);
      break;
    }
    case "waypoint": {
      header(P, "Wegpunkt");
      P.text("Treffpunkt", 2, LINE[0], { bold: true });
      P.text("von ANNA", 2, LINE[1]);
      P.text(dist(650), 2, LINE[2] + 3, { px: 16, bold: true });
      P.circle(110, 36, 13);
      P.poly([
        [104, 26],
        [112, 38],
        [106, 40],
      ]);
      break;
    }
    case "boot": {
      // Startbild: Name groß, Version klein
      P.text("ThinkKira", 64, 12, { px: 20, bold: true, align: "center" });
      P.text("GAT562 30S T9", 64, 36, { align: "center" });
      P.text("0.1.0", 64, 50, { align: "center" });
      break;
    }
    case "compose": {
      header(P, "To: #LongFast");
      P.text("Bin gleich da, wa", 2, LINE[0]);
      P.rect(2 + P.width("Bin gleich da, wa"), LINE[0], 1, 11);
      P.line(0, 51, W - 1, 51);
      P.text("9: w x y z W X Y Z", 2, 53, { px: 9 });
      P.text("23/200", 126, LINE[2], { align: "right", px: 9 });
      break;
    }
    case "canned": {
      header(P, "To: #LongFast");
      const list = d.replies.length ? d.replies : ["(keine)"];
      const off = Math.max(0, Math.min(step % list.length, list.length - 4));
      list.slice(off, off + 4).forEach((r, i) => {
        const y = LINE[i] - 1;
        if (off + i === step % list.length) {
          P.rect(0, y, W, 11);
          P.text(r, 3, y, { color: P.bg });
        } else P.text(r, 3, y);
      });
      break;
    }
    case "menu": {
      header(P, "Aktion");
      ["Zurück", "Nachricht senden", "Position senden", "Bluetooth aus"].forEach((r, i) => {
        const y = LINE[i] - 1;
        if (i === 1) {
          P.rect(0, y, W, 11);
          P.text("> " + r, 3, y, { color: P.bg });
        } else P.text("  " + r, 3, y);
      });
      break;
    }
    case "banner": {
      drawScreen(ctx, "home");
      P.rect(8, 16, 112, 38, P.bg);
      P.frame(8, 16, 112, 38);
      P.text("Neue Nachricht", 64, 19, { align: "center", bold: true });
      P.text(`${nodeName("Anna Berg", "ANNA")}: Treffen 18h?`, 64, 33, { align: "center" });
      break;
    }
    case "pin": {
      header(P, "Bluetooth");
      P.text("Kopplung mit Handy", 64, LINE[0], { align: "center" });
      P.text("123 456", 64, LINE[1] + 2, { px: 22, bold: true, align: "center" });
      P.text(`Name: ${d.shortName || "KIRA"}_a3f1`, 64, LINE[3] + 3, { align: "center", px: 9 });
      break;
    }
  }
}

// 1-Bit wie das echte OLED, vergrößert in Display-Farbe
function renderInto(canvas, id, step, zoom) {
  const off = document.createElement("canvas");
  off.width = W;
  off.height = H;
  const ctx = off.getContext("2d");
  drawScreen(ctx, id, step);
  const px = ctx.getImageData(0, 0, W, H).data;
  const big = canvas.getContext("2d");
  big.fillStyle = "#05070a";
  big.fillRect(0, 0, W * zoom, H * zoom);
  const on = COLORS[d.color][1];
  const gap = zoom >= 3 ? 1 : 0;
  for (let y0 = 0; y0 < H; y0++) {
    const y = d.flip ? H - 1 - y0 : y0;
    big.fillStyle = d.color === "gelbblau" && y0 < 16 ? "#ffd84a" : on;
    for (let x0 = 0; x0 < W; x0++) {
      const x = d.flip ? W - 1 - x0 : x0;
      if (px[(y * W + x) * 4] > 110) big.fillRect(x0 * zoom, y0 * zoom, zoom - gap, zoom - gap);
    }
  }
}

let step = 0;
function renderPreview() {
  const all = [...PAGES, ...EXTRA];
  const item = all.find((p) => p.id === sel) || PAGES[0];
  const rot = rotation();
  const idx = rot.findIndex((p) => p.id === sel);
  ui.title.textContent = idx >= 0 ? `Seite ${idx + 1}/${rot.length}: ${item.name}` : item.name;
  ui.hint.textContent = !shown(sel) ? "Diese Seite ist ausgeblendet." : sel === "nodes" ? "Knotenliste wechselt am Gerät alle paar Sekunden die Ansicht (hier: „Weiter“)." : sel === "canned" ? "Steuerkreuz hoch/runter wählt, OK sendet (hier: „Weiter“)." : "";
  renderInto(ui.big, sel, step, ZOOM);
  for (const [id, c] of ui.thumbs) renderInto(c, id, 0, 1);
}

// ---------- Bedienfeld ----------
const field = (title, ...kids) => el("fieldset", { class: "border rounded p-3 mb-3" }, el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, title), ...kids);
const check1 = (key, label, help) =>
  el(
    "div",
    { class: "form-check" },
    el("input", { class: "form-check-input", type: "checkbox", id: "tkg-" + key, checked: d[key], onchange: (e) => ((d[key] = e.target.checked), changed()) }),
    el("label", { class: "form-check-label", for: "tkg-" + key }, label, help ? el("span", { class: "text-muted small" }, " – " + help) : null),
  );
const num = (key, label, max) =>
  el(
    "div",
    { class: "col-sm-6" },
    el("label", { class: "form-label small mb-0" }, label),
    el("input", { class: "form-control form-control-sm", type: "number", min: 0, max, value: d[key], onchange: (e) => ((d[key] = Math.max(0, Math.min(max, +e.target.value || 0))), changed()) }),
  );
const txt = (key, label, max) =>
  el(
    "div",
    { class: "col-sm-6" },
    el("label", { class: "form-label small mb-0" }, label),
    el("input", { class: "form-control form-control-sm", maxlength: max, value: d[key], onchange: (e) => ((d[key] = e.target.value.slice(0, max)), changed()) }),
  );

function changed() {
  save();
  renderPreview();
  ui.cli.value = cliText();
}

function thumb(p) {
  const c = el("canvas", { width: W, height: H, style: { width: "128px", height: "64px", imageRendering: "pixelated", cursor: "pointer" }, class: "rounded" });
  ui.thumbs.push([p.id, c]);
  const active = sel === p.id;
  return el(
    "div",
    {
      class: "text-center p-1 rounded " + (active ? "border border-primary" : "border"),
      style: { width: "140px", opacity: shown(p.id) ? 1 : 0.4 },
      onclick: () => {
        sel = p.id;
        step = 0;
        render();
      },
    },
    c,
    el("div", { class: "small text-truncate", title: p.name }, p.name.replace(/ \(.*\)$/, "")),
  );
}

function render() {
  ui.thumbs = [];
  ui.big = el("canvas", { width: W * ZOOM, height: H * ZOOM, class: "rounded", style: { maxWidth: "100%", imageRendering: "pixelated", background: "#05070a" } });
  ui.title = el("div", { class: "fw-bold mb-2" });
  ui.hint = el("div", { class: "form-text" });
  const rot = PAGES.filter((p) => shown(p.id));
  const go = (dir) => () => {
    const list = rotation();
    const i = list.findIndex((p) => p.id === sel);
    if (i < 0) sel = list[0]?.id || "home";
    else sel = list[(i + dir + list.length) % list.length].id;
    step = 0;
    render();
  };

  const preview = field(
    "Vorschau 128×64",
    ui.title,
    el("div", { class: "p-3 rounded", style: { background: "#2b2f36", display: "inline-block", maxWidth: "100%" } }, ui.big),
    el(
      "div",
      { class: "mt-2 d-flex flex-wrap gap-2" },
      el("button", { type: "button", class: "btn btn-sm btn-outline-secondary", onclick: go(-1) }, icon("caret-left"), "Seite"),
      el("button", { type: "button", class: "btn btn-sm btn-outline-secondary", onclick: go(1) }, "Seite", icon("caret-right", "ms-1")),
      el("button", { type: "button", class: "btn btn-sm btn-outline-secondary", onclick: () => (step++, renderPreview()) }, icon("redo"), "Weiter"),
    ),
    ui.hint,
    el("div", { class: "form-text" }, "Beispielwerte, Schrift wie am Gerät (Arial 10). Kleine Abweichungen möglich."),
  );

  const pages = field(
    "Seiten der Firmware (Reihenfolge fest)",
    el(
      "ul",
      { class: "list-group mb-2" },
      ...PAGES.map((p) =>
        el(
          "li",
          { class: "list-group-item d-flex align-items-center gap-2 py-1" },
          el("input", {
            class: "form-check-input m-0",
            type: "checkbox",
            checked: shown(p.id),
            disabled: !p.hide,
            title: p.hide ? "ein/aus" : "immer an",
            onchange: (e) => {
              d.hidden = e.target.checked ? d.hidden.filter((x) => x !== p.id) : [...d.hidden, p.id];
              changed();
              render();
            },
          }),
          el("a", { href: "#", class: "flex-grow-1 text-decoration-none" + (shown(p.id) ? "" : " text-muted"), onclick: (e) => (e.preventDefault(), (sel = p.id), (step = 0), render()) }, p.name),
        ),
      ),
    ),
    el("div", { class: "form-text" }, "Am Gerät: Menü-Taste → Bildschirme ein/aus. Nachrichten bleiben immer an."),
  );

  const extra = field("Weitere Bildschirme", el("div", { class: "d-flex flex-wrap gap-2" }, ...EXTRA.map(thumb)));
  const strip = field("Alle Seiten", el("div", { class: "d-flex flex-wrap gap-2" }, ...rot.map(thumb)));

  const settings = field(
    "Anzeige",
    el(
      "div",
      { class: "row g-2 mb-2" },
      txt("longName", "Gerätename (lang)", 39),
      txt("shortName", "Kurzname (4 Zeichen)", 4),
      num("screenOn", "Display aus nach (s, 0 = Standard 10 min)", 3600),
      num("carousel", "Seiten automatisch wechseln (s, 0 = aus)", 3600),
      el(
        "div",
        { class: "col-sm-6" },
        el("label", { class: "form-label small mb-0" }, "Display-Farbe (nur Vorschau)"),
        el("select", { class: "form-select form-select-sm", onchange: (e) => ((d.color = e.target.value), changed()) }, ...Object.entries(COLORS).map(([k, [n]]) => el("option", { value: k, selected: d.color === k }, n))),
      ),
    ),
    check1("use12h", "12-Stunden-Uhr"),
    check1("analogClock", "Uhr analog", "am Gerät im Menü einstellen"),
    check1("headingBold", "Überschriften fett"),
    check1("inverted", "Kopfzeile nicht hinterlegt", "Anzeige-Modus „invertiert“"),
    check1("flip", "Display um 180° drehen"),
    check1("imperial", "Meilen/Fuß statt km/m"),
    check1("northTop", "Kompass: Norden oben"),
    check1("longNames", "Lange Knotennamen"),
    check1("bubbles", "Nachrichten als Sprechblasen"),
    check1("radar", "Radar statt Richtungsliste"),
  );

  const replies = field(
    "Schnellantworten (bis 20, im Nachrichtenfeld per Steuerkreuz)",
    el(
      "div",
      {},
      ...d.replies.map((r, i) =>
        el(
          "div",
          { class: "input-group input-group-sm mb-1" },
          el("span", { class: "input-group-text", style: { width: "2.4rem" } }, String(i + 1)),
          el("input", { class: "form-control", maxlength: 40, value: r, onchange: (e) => ((d.replies[i] = e.target.value.replace(/\|/g, "/")), changed()) }),
          el("button", { type: "button", class: "btn btn-outline-secondary", title: "entfernen", onclick: () => (d.replies.splice(i, 1), changed(), render()) }, icon("times", "me-0")),
        ),
      ),
    ),
    d.replies.length < 20 ? el("button", { type: "button", class: "btn btn-sm btn-outline-secondary", onclick: () => (d.replies.push("Neu"), changed(), render()) }, icon("plus"), "Antwort dazu") : null,
    el("div", { class: "form-text" }, "Zusammen höchstens 200 Zeichen."),
  );

  ui.cli = el("textarea", { class: "form-control form-control-sm font-monospace", rows: 6, readonly: true });
  const file = field(
    "Ergebnis",
    el("button", { type: "button", class: "btn btn-sm btn-primary me-2 mb-2", onclick: exportDesign }, icon("file-download"), "Design-Datei"),
    el("button", { type: "button", class: "btn btn-sm btn-outline-secondary me-2 mb-2", onclick: importDesign }, icon("file-upload"), "Importieren"),
    el("button", { type: "button", class: "btn btn-sm btn-outline-danger mb-2", onclick: () => confirm("Auf Vorgabe zurücksetzen?") && ((d = copy(DEFAULT)), (sel = "home"), changed(), render()) }, icon("undo"), "Zurücksetzen"),
    el("label", { class: "form-label small mb-0 mt-2" }, "Aufs Gerät übertragen (USB, Meshtastic-Kommandozeile):"),
    ui.cli,
    el("button", { type: "button", class: "btn btn-sm btn-outline-secondary mt-2", onclick: () => navigator.clipboard?.writeText(ui.cli.value) }, icon("copy"), "Befehle kopieren"),
    el("div", { class: "form-text" }, "Der Entwurf bleibt in diesem Browser gespeichert. Übertragen direkt aus dem Designer kommt mit einer späteren Version."),
  );

  root.replaceChildren(
    el(
      "div",
      { class: "row g-3" },
      el("div", { class: "col-lg-6" }, el("div", { class: "position-sticky", style: { top: "1rem" } }, preview, strip, extra)),
      el("div", { class: "col-lg-6" }, pages, settings, replies, file),
    ),
  );
  ui.cli.value = cliText();
  renderPreview();
}

// Meshtastic-CLI: meshtastic --port COMx --set … (eine Zeile, ein Neustart)
function cliText() {
  const q = (s) => '"' + String(s).replace(/"/g, "'") + '"';
  const sets = [
    ["display.screen_on_secs", d.screenOn],
    ["display.auto_screen_carousel_secs", d.carousel],
    ["display.use_12h_clock", d.use12h],
    ["display.heading_bold", d.headingBold],
    ["display.displaymode", d.inverted ? "INVERTED" : "DEFAULT"],
    ["display.flip_screen", d.flip],
    ["display.units", d.imperial ? "IMPERIAL" : "METRIC"],
    ["display.compass_north_top", d.northTop],
    ["display.use_long_node_name", d.longNames],
    ["display.enable_message_bubbles", d.bubbles],
    ["display.bearings_view_radar", d.radar],
  ]
    .map(([k, v]) => `--set ${k} ${v}`)
    .join(" ");
  const lines = [`meshtastic ${sets}`];
  if (d.longName || d.shortName) lines.push(`meshtastic --set-owner ${q(d.longName || "Kira")} --set-owner-short ${q(d.shortName || "KIRA")}`);
  lines.push(`meshtastic --set canned_message.enabled true --set-canned-message ${q(d.replies.join("|").slice(0, 200))}`);
  return lines.join("\n");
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
      sel = "home";
      changed();
      render();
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
