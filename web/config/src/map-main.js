// ThinkKiraGAT Karte & Wegpunkte (wie ThinkKiraM5) – Deutschland-Karte (OpenStreetMap), Wegpunkte per Klick setzen,
// als GPX auf dem PC speichern/laden und mit dem Gerät austauschen (USB, Bluetooth).
// Einbettung: <div id="tk-gat-map"></div> + dieses Modul. Die Leaflet-Darstellung bringt das Modul selbst mit.
// SPDX-License-Identifier: GPL-3.0-only
import "./shim.js";
import { takeSharedPoint, clickMapTab } from "./shared-wp.js";
import L from "leaflet";
import leafletCss from "leaflet/dist/leaflet.css?inline";
import { el } from "./form.js";
import { KiraLink } from "./live.js";
import { deviceBar, barButton, showMsg } from "./devicebar.js";
import { ALL_CATEGORIES, CATEGORIES, MAX_SPAN, buildMap, fetchOsm } from "./mapgen.js";
import { MapUpload } from "./mapupload.js";

const KEY = "thinkkira-waypoints";
const MAX_DEVICE = 64; // so viele Wegpunkte speichert das Gerät
const NAME_MAX = 19;

let root, map, layer;
let wps = load(); // { id, name, lat, lon }
let selected = null;
let wpHidden = false; // „Alle verstecken“: Wegpunkte nicht auf der Karte zeigen
let panelOpen = true; // Aufklapp-Bereich unter der Geräte-Leiste

// ---------- Gerät ----------
const live = { status: "nicht verbunden", version: null, dev: null, buf: [], uploading: false };
const link = new KiraLink(onDeviceText, (text, ok) => {
  live.status = text;
  live.dev = null;
  routeBuf = null;
  routeBusy = false;
  routeQueue = [];
  trackBuf = null; // Verbindung neu/weg: eine laufende Abfrage ist hinfällig
  bulk = null;
  live.wpImport = false;
  live.old = false;
  live.oldVersion = null;
  if (!ok) stopPos();
  drawNodes();
  if (ok) ["get", "wpl"].forEach((c) => link.send(c));
  renderSide();
  if (text.startsWith("Verbindung verloren")) msg(text + " Bitte neu verbinden.", true);
});

function onDeviceText(text) {
  lastDeviceText = Date.now();
  const f = text.split("|");
  if (f[0] === "m") live.version = f[2];
  else if (f[0] === "p" && f[1] === "end") {
    live.dev = live.buf;
    live.buf = [];
    if (live.wpImport) {
      live.wpImport = false;
      fromDevice();
    }
  } else if (f[0] === "p") live.buf.push({ name: f[2], lat: +f[3] * 1e-7, lon: +f[4] * 1e-7 });
  else if (f[0] === "t") return onTrackChunk(text.slice(2));
  else if (f[0] === "tk") return onTrackList(f);
  else if (f[0] === "P") return onPos(f);
  else if (f[0] === "k" && live.old && f[1] === "end") {
    live.oldVersion = f[2]; // Antwort auf kget: Version der alten Firmware
    msg(oldText(), true);
  } else if (f[0] === "k") {
    mapper.onText(text);
    return;
  }
  else if (f[0] === "R") return onRouteText(f);
  else if (f[0] === "err" && f[1]?.startsWith("Karte") && off.up) return void mapper.onText(text);
  else if (f[0] === "err" && f[1] === "unbekannter Befehl" && !live.version) {
    // Gerät mit Firmware vor 0.8.0: kennt die Karten-Befehle nicht. Alles Laufende abbrechen, Version über kget erfragen.
    if (!live.old) {
      live.old = true;
      bulk = null;
      trackBuf = null;
      clearTimeout(trackTimer);
      live.wpImport = false;
      live.uploading = false;
      routeBusy = false;
      routeQueue = [];
      link.send("kget");
      msg(oldText(), true);
    }
  } else if (f[0] === "err") {
    routeBusy = false;
    routeQueue = [];
    msg("Gerät meldet: " + f[1], true);
  }
  else return;
  renderSide();
}

// Alle Karten-Funktionen gibt es bei ThinkKiraGAT ab 0.8.0 (die Stufen von ThinkKiraM5 gelten hier nicht)
const versionAtLeast = (v) => {
  const a = (v ?? "0").split(".").map(Number),
    b = [0, 8, 0];
  for (let i = 0; i < 3; i++) if ((a[i] || 0) !== b[i]) return (a[i] || 0) > b[i];
  return true;
};

// „Alles …“: Ergebnisse von Wegpunkten, Routen und Track sammeln und als eine Meldung zeigen
let bulk = null; // { wait: Set, out: [], bad }
function report(key, text, bad = false) {
  if (!bulk?.wait.has(key)) return msg(text, bad);
  bulk.wait.delete(key);
  bulk.out.push(text);
  bulk.bad ||= bad;
  if (bulk.wait.size) return;
  const b = bulk;
  bulk = null;
  msg(b.out.join(" "), b.bad);
  renderSide();
}
function startBulk(keys) {
  const b = (bulk = keys.length ? { wait: new Set(keys), out: [], bad: false } : null);
  // fehlt eine Antwort, nach 30 s zeigen, was da ist, statt die Knöpfe gesperrt zu lassen
  setTimeout(() => {
    if (bulk !== b) return;
    bulk = null;
    msg([...b.out, "Das Gerät hat nicht auf alles geantwortet. Bitte nochmal versuchen."].join(" "), true);
    renderSide();
  }, 30000);
}

const same = (a, b) => a.name === b.name && Math.abs(a.lat - b.lat) < 2e-6 && Math.abs(a.lon - b.lon) < 2e-6;

async function upload() {
  if (!live.dev) return report("wp", "Das Gerät hat seine Wegpunkte noch nicht geschickt. Bitte kurz warten.", true);
  const todo = wps.filter((w) => !live.dev.some((d) => same(d, w)));
  if (!todo.length) return report("wp", wps.length ? "Alle Wegpunkte sind schon auf dem Gerät." : "Keine Wegpunkte zum Hochladen.");
  const free = MAX_DEVICE - live.dev.length;
  if (todo.length > free) return report("wp", `Auf dem Gerät ist nur Platz für ${free} weitere Wegpunkte (höchstens ${MAX_DEVICE}). Bitte auf dem Gerät welche löschen oder weniger auswählen.`, true);
  const quiet = versionAtLeast(live.version, "0.5.1");
  live.uploading = true;
  renderSide();
  for (const w of todo) {
    link.send(`${quiet ? "wpq" : "wpa"}|${cleanName(w.name)}|${Math.round(w.lat * 1e7)}|${Math.round(w.lon * 1e7)}`);
    await new Promise((r) => setTimeout(r, quiet ? 150 : 600));
  }
  live.dev = null;
  link.send("wpl");
  live.uploading = false;
  report("wp", `${todo.length} Wegpunkt${todo.length === 1 ? "" : "e"} aufs Gerät geladen.`);
  renderSide();
}

function fromDevice() {
  if (!live.dev) return report("wp", "Das Gerät hat seine Wegpunkte noch nicht geschickt. Bitte kurz warten.", true);
  const add = live.dev.filter((d) => !wps.some((w) => same(d, w)));
  add.forEach((d) => wps.push({ id: newId(), ...d }));
  save();
  drawMarkers();
  if (add.length) fitAll();
  report("wp", add.length ? `${add.length} Wegpunkt${add.length === 1 ? "" : "e"} vom Gerät übernommen.` : "Keine neuen Wegpunkte auf dem Gerät.");
  renderSide();
}

// ---------- Daten ----------
function load() {
  try {
    const a = JSON.parse(localStorage.getItem(KEY) ?? "[]");
    return Array.isArray(a) ? a.filter((w) => isFinite(w.lat) && isFinite(w.lon)) : [];
  } catch {
    return [];
  }
}
function save() {
  localStorage.setItem(KEY, JSON.stringify(wps));
}
const newId = () => Math.random().toString(36).slice(2, 10);
const cleanName = (n) => String(n ?? "").replace(/[|\n\r]/g, " ").trim().slice(0, NAME_MAX) || "WP";
function nextName() {
  for (let i = 1; ; i++) if (!wps.some((w) => w.name === "WP " + i)) return "WP " + i;
}

function toGpx(list) {
  const esc = (s) => String(s).replace(/[<>&"]/g, (c) => ({ "<": "&lt;", ">": "&gt;", "&": "&amp;", '"': "&quot;" })[c]);
  const body = list.map((w) => `  <wpt lat="${w.lat.toFixed(7)}" lon="${w.lon.toFixed(7)}"><name>${esc(w.name)}</name></wpt>`).join("\n");
  return `<?xml version="1.0" encoding="UTF-8"?>\n<gpx version="1.1" creator="ThinkKira" xmlns="http://www.topografix.com/GPX/1/1">\n${body}\n</gpx>\n`;
}
function parseGpx(text) {
  const doc = new DOMParser().parseFromString(text, "application/xml");
  if (doc.querySelector("parsererror")) throw new Error("Die Datei ist keine gültige GPX-Datei.");
  return [...doc.querySelectorAll("wpt")]
    .map((w) => ({ id: newId(), lat: parseFloat(w.getAttribute("lat")), lon: parseFloat(w.getAttribute("lon")), name: cleanName(w.querySelector("name")?.textContent) }))
    .filter((w) => isFinite(w.lat) && isFinite(w.lon) && Math.abs(w.lat) <= 90 && Math.abs(w.lon) <= 180);
}

function saveGpx() {
  if (!wps.length) return msg("Es sind noch keine Wegpunkte gesetzt.", true);
  const a = el("a", { href: URL.createObjectURL(new Blob([toGpx(wps)], { type: "application/gpx+xml" })), download: "thinkkira-wegpunkte.gpx" });
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}

function loadGpx() {
  const inp = el("input", { type: "file", accept: ".gpx,application/gpx+xml,application/xml" });
  inp.addEventListener("change", async () => {
    const f = inp.files[0];
    if (!f) return;
    try {
      const text = await f.text();
      const list = parseGpx(text);
      const tr = parseTrack(text);
      if (tr.length >= 2) setTrack(tr, f.name.replace(/\.gpx$/i, ""));
      if (!list.length) return tr.length >= 2 ? msg(`Track mit ${tr.length} Punkten geladen.`) : msg("In der Datei sind keine Wegpunkte und kein Track.", true);
      const add = list.filter((n) => !wps.some((w) => same(w, n)));
      wps.push(...add);
      save();
      drawMarkers();
      fitAll();
      renderSide();
      msg(`${add.length} Wegpunkt${add.length === 1 ? "" : "e"} aus der Datei geladen.` + (tr.length >= 2 ? ` Dazu ein Track mit ${tr.length} Punkten.` : ""));
    } catch (e) {
      msg(e.message, true);
    }
  });
  inp.click();
}

// ---------- Karte ----------
function icon(w) {
  const color = w.id === selected ? "#dc3545" : "#0d6efd";
  return L.divIcon({
    className: "",
    html: `<i class="fas fa-map-marker-alt" style="font-size:28px;color:${color};text-shadow:0 0 2px #fff"></i>`,
    iconSize: [22, 28],
    iconAnchor: [11, 28],
    tooltipAnchor: [0, -26],
  });
}

function drawMarkers() {
  layer.clearLayers();
  if (wpHidden) return;
  for (const w of wps) {
    const m = L.marker([w.lat, w.lon], { icon: icon(w), draggable: true, title: w.name });
    m.bindTooltip(w.name, { permanent: true, direction: "top", className: "small" });
    m.on("click", () => select(w.id));
    m.on("dragend", () => {
      const p = m.getLatLng();
      w.lat = +p.lat.toFixed(7);
      w.lon = +p.lng.toFixed(7);
      save();
      renderSide();
    });
    layer.addLayer(m);
  }
}

function select(id, pan = false) {
  selected = id;
  drawMarkers();
  renderSide();
  const w = wps.find((x) => x.id === id);
  if (pan && w) map.setView([w.lat, w.lon], Math.max(map.getZoom(), 14));
  root.querySelector(`[data-wp="${id}"]`)?.scrollIntoView({ block: "nearest" });
}

function fitAll() {
  if (wps.length === 1) map.setView([wps[0].lat, wps[0].lon], 14);
  else if (wps.length) map.fitBounds(L.latLngBounds(wps.map((w) => [w.lat, w.lon])), { padding: [30, 30], maxZoom: 15 });
}

async function search(q) {
  q = q.trim();
  if (!q) return;
  try {
    const r = await fetch("https://nominatim.openstreetmap.org/search?format=json&limit=1&accept-language=de&q=" + encodeURIComponent(q));
    const [hit] = await r.json();
    if (!hit) return msg("Ort nicht gefunden.", true);
    map.setView([+hit.lat, +hit.lon], 14);
  } catch {
    msg("Die Ortssuche ist gerade nicht erreichbar.", true);
  }
}

// ---------- Eigene Offline-Karte ----------
// area: null | { pick: [erste Ecke] } | { box: [s, w, n, e] }; result: { bytes, level, name }
const off = { area: null, rect: null, m1: null, m2: null, edges: null, corners: [], busy: false, status: "", result: null, data: null, dataBox: null, dataCats: [], cats: loadCats() };
// Gewählte Inhalte der eigenen Karte (Standard: alles)
function loadCats() {
  try {
    const c = JSON.parse(localStorage.getItem("tk-map-cats") || "null");
    if (Array.isArray(c) && c.length) return c.filter((k) => ALL_CATEGORIES.includes(k));
  } catch {}
  return [...ALL_CATEGORIES];
}
const sameBox = (a, b) => !!a && !!b && a.every((v, i) => v === b[i]);
// Haken geändert: liegen die Daten schon vor (gleiches Gebiet, keine neue Art), sofort neu bauen und die Größe zeigen
async function setCat(key, on) {
  off.cats = on ? [...new Set([...off.cats, key])] : off.cats.filter((k) => k !== key);
  localStorage.setItem("tk-map-cats", JSON.stringify(off.cats));
  const box = off.area?.box;
  if (off.data && sameBox(box, off.dataBox) && off.cats.every((k) => off.dataCats.includes(k)) && off.cats.length) {
    off.busy = true;
    renderSide();
    off.result = { ...off.result, ...(await buildMap(off.data, box, 700, off.cats, () => {})) };
    off.busy = false;
  } else if (off.result) off.result = { ...off.result, stale: true };
  renderSide();
}
const KM = (box) => [(box[2] - box[0]) * 111.1, (box[3] - box[1]) * 111.3 * Math.cos((((box[0] + box[2]) / 2) * Math.PI) / 180)];
const tooBig = (box) => box[2] - box[0] > MAX_SPAN.lat + 1e-3 || box[3] - box[1] > MAX_SPAN.lon + 1e-3;

// Ecke als nummerierter, verschiebbarer Punkt
const cornerIcon = (n) =>
  L.divIcon({
    className: "",
    html: `<div style="width:26px;height:26px;border-radius:50%;background:#198754;color:#fff;font-weight:bold;display:flex;align-items:center;justify-content:center;border:2px solid #fff;box-shadow:0 0 3px #000;cursor:move">${n}</div>`,
    iconSize: [26, 26],
    iconAnchor: [13, 13],
  });

// Rechteck aus den Ecken neu zeichnen; beim Ziehen bleibt das Gebiet höchstens so groß wie erlaubt
function drawArea() {
  const [c1, c2] = off.corners;
  if (!c1) return;
  if (!off.m1) {
    off.m1 = L.marker(c1, { icon: cornerIcon(1), draggable: true, title: "Ecke 1 – ziehen zum Verschieben" }).addTo(map);
    off.m1.on("drag", () => dragCorner(0));
    off.m1.on("dragend", () => setArea());
  }
  off.m1.setLatLng(c1);
  if (!c2) return;
  if (!off.m2) {
    off.m2 = L.marker(c2, { icon: cornerIcon(2), draggable: true, title: "Ecke 2 – ziehen zum Verschieben" }).addTo(map);
    off.m2.on("drag", () => dragCorner(1));
    off.m2.on("dragend", () => setArea());
  }
  off.m2.setLatLng(c2);
  const box = boxOf();
  const style = { color: tooBig(box) ? "#dc3545" : "#198754", weight: 3, fillOpacity: 0.08, interactive: false };
  if (off.rect) off.rect.setBounds([[box[0], box[1]], [box[2], box[3]]]).setStyle(style);
  else off.rect = L.rectangle([[box[0], box[1]], [box[2], box[3]]], style).addTo(map);
  // Griffe in der Mitte jeder Seite: Grenze einzeln verschieben
  const mid = { n: [box[2], (box[1] + box[3]) / 2], s: [box[0], (box[1] + box[3]) / 2], w: [(box[0] + box[2]) / 2, box[1]], e: [(box[0] + box[2]) / 2, box[3]] };
  if (!off.edges) {
    off.edges = {};
    for (const k of Object.keys(mid)) {
      const ns = k === "n" || k === "s";
      const m = L.marker(mid[k], {
        icon: L.divIcon({ className: "", html: `<div style="width:${ns ? 30 : 12}px;height:${ns ? 12 : 30}px;border-radius:4px;background:#fff;border:2px solid #198754;box-shadow:0 0 3px #000;cursor:${ns ? "ns" : "ew"}-resize"></div>`, iconSize: ns ? [30, 12] : [12, 30], iconAnchor: ns ? [15, 6] : [6, 15] }),
        draggable: true,
        title: "Grenze verschieben",
      }).addTo(map);
      m.on("drag", () => dragEdge(k));
      m.on("dragend", () => setArea());
      off.edges[k] = m;
    }
  } else for (const k of Object.keys(mid)) off.edges[k].setLatLng(mid[k]);
}

// eine Seite verschieben: mindestens etwa 500 m, höchstens bis zur erlaubten Größe
function dragEdge(k) {
  const p = off.edges[k].getLatLng();
  const [s, w, n, e] = boxOf();
  const MIN = 0.005;
  const set = (isLat, oldV, v) => {
    for (const c of off.corners) {
      if (isLat && c.lat === oldV) c.lat = v;
      if (!isLat && c.lng === oldV) c.lng = v;
    }
  };
  if (k === "n") set(true, n, Math.min(s + MAX_SPAN.lat, Math.max(s + MIN, p.lat)));
  if (k === "s") set(true, s, Math.max(n - MAX_SPAN.lat, Math.min(n - MIN, p.lat)));
  if (k === "e") set(false, e, Math.min(w + MAX_SPAN.lon, Math.max(w + MIN, p.lng)));
  if (k === "w") set(false, w, Math.max(e - MAX_SPAN.lon, Math.min(e - MIN, p.lng)));
  off.corners = off.corners.map((c) => L.latLng(c.lat, c.lng));
  off.result = null;
  drawArea();
  const info = root.querySelector(".tk-area-info");
  if (info) info.textContent = areaText(boxOf());
}

const boxOf = () => {
  const [a, b] = off.corners;
  return [Math.min(a.lat, b.lat), Math.min(a.lng, b.lng), Math.max(a.lat, b.lat), Math.max(a.lng, b.lng)];
};

function dragCorner(i) {
  const m = i ? off.m2 : off.m1;
  let p = m.getLatLng();
  const other = off.corners[1 - i];
  if (other) {
    // nicht größer als erlaubt: die gezogene Ecke bleibt am Rand stehen
    const lat = Math.max(other.lat - MAX_SPAN.lat, Math.min(other.lat + MAX_SPAN.lat, p.lat));
    const lng = Math.max(other.lng - MAX_SPAN.lon, Math.min(other.lng + MAX_SPAN.lon, p.lng));
    if (lat !== p.lat || lng !== p.lng) {
      p = L.latLng(lat, lng);
      m.setLatLng(p);
    }
  }
  off.corners[i] = p;
  off.result = null;
  drawArea();
  const info = root.querySelector(".tk-area-info");
  if (info && off.corners[1]) info.textContent = areaText(boxOf());
}

function clearArea() {
  off.m1?.remove();
  off.m2?.remove();
  off.rect?.remove();
  Object.values(off.edges ?? {}).forEach((m) => m.remove());
  off.m1 = off.m2 = off.rect = off.edges = null;
  off.corners = [];
  off.area = null;
  off.result = null;
}

function setArea(box) {
  if (box) {
    clearArea();
    off.corners = [L.latLng(box[0], box[1]), L.latLng(box[2], box[3])];
  }
  if (off.corners.length === 2) {
    off.area = { box: boxOf().map((x) => +x.toFixed(4)) };
    drawArea();
  }
  off.result = null;
  renderSide();
}

function areaClick(ll) {
  if (!off.area?.pick) return false;
  if (!off.corners.length) {
    off.corners = [ll];
    drawArea();
    msg("Ecke 1 ist gesetzt. Jetzt die gegenüberliegende Ecke 2 anklicken.");
    return true;
  }
  let p = ll;
  const a = off.corners[0];
  p = L.latLng(Math.max(a.lat - MAX_SPAN.lat, Math.min(a.lat + MAX_SPAN.lat, p.lat)), Math.max(a.lng - MAX_SPAN.lon, Math.min(a.lng + MAX_SPAN.lon, p.lng)));
  off.corners[1] = p;
  if (p.lat !== ll.lat || p.lng !== ll.lng) msg("Das Gebiet wurde auf die erlaubte Größe begrenzt.");
  else msg("Ecke 2 ist gesetzt. Die Ecken lassen sich noch verschieben.");
  setArea();
  return true;
}

const areaText = (box) => {
  const [h, w] = KM(box);
  return `Gebiet: ${w.toFixed(0)} × ${h.toFixed(0)} km` + (tooBig(box) ? " – zu groß, höchstens etwa 80 × 90 km. Ecken oder Seiten zusammenschieben." : ". Ecken (1, 2) und Seiten lassen sich verschieben, bis die Höchstgröße erreicht ist.");
};

async function makeOffline() {
  const box = off.area?.box;
  if (!box) return;
  if (tooBig(box)) return msg("Das Gebiet ist zu groß. Bitte höchstens etwa 80 × 90 km wählen.", true);
  const [hk, wk] = KM(box);
  if (hk * wk > 40 * 40 && off.cats.some((k) => k === "res" || k === "track" || k === "path"))
    return msg(`Mit Wohnstraßen, Feld- oder Wanderwegen passt höchstens etwa 15 × 15 km (gewählt: ${wk.toFixed(0)} × ${hk.toFixed(0)} km). Gebiet verkleinern oder diese Haken entfernen.`, true);
  off.busy = true;
  off.result = null;
  const status = (t) => {
    off.status = t;
    renderSide();
  };
  try {
    const data = await fetchOsm(box, status, off.cats);
    off.data = data;
    off.dataBox = [...box];
    off.dataCats = [...off.cats];
    const r = await buildMap(data, box, 700, off.cats, status);
    const rank = { city: 0, town: 1, village: 2 };
    const place = data.elements
      .filter((x) => x.type === "node" && rank[x.tags?.place] !== undefined && x.tags.name && x.lat >= box[0] && x.lat <= box[2] && x.lon >= box[1] && x.lon <= box[3])
      .sort((a, b) => rank[a.tags.place] - rank[b.tags.place] || (+b.tags.population || 0) - (+a.tags.population || 0))[0];
    const slug = (place?.tags.name ?? "gebiet").toLowerCase().replace(/ä/g, "ae").replace(/ö/g, "oe").replace(/ü/g, "ue").replace(/ß/g, "ss").replace(/[^a-z0-9]+/g, "-").replace(/^-|-$/g, "");
    off.result = { ...r, name: `karte-${slug || "gebiet"}.tkm`, place: place?.tags.name };
    off.status = "";
  } catch (e) {
    off.status = "";
    msg(e.message ?? String(e), true);
  }
  off.busy = false;
  renderSide();
}

// Gebaute Karte direkt aufs Gerät (wie im Konfigurator, gleiche Übertragung)
const mapper = new MapUpload(() => link.device, () => link.myNode);
async function offlineToDevice() {
  const r = off.result;
  if (!r || !r.fits || r.stale || !link.connected) return;
  if (!versionAtLeast(live.version, "0.4.1")) return msg("Für Karten bitte zuerst im Loader die neueste ThinkKiraGAT installieren.", true);
  if (!confirm(`Karte „${r.place ?? r.name}“ (${Math.round(r.bytes.length / 1024)} KB) aufs Gerät laden? Eine vorhandene Offline-Karte wird ersetzt. Dauert per USB einige Minuten.`)) return;
  off.up = { sent: 0, total: r.bytes.length, cancel: false };
  renderSide();
  try {
    await mapper.upload(r.bytes, {
      label: r.name,
      cancelled: () => off.up?.cancel,
      onProgress: (sent) => {
        off.up.sent = sent;
        renderSide();
      },
    });
    msg(`Karte aufs Gerät geladen (${Math.round(r.bytes.length / 1024)} KB). Am Gerät: Seite „Karte“.`);
  } catch (e) {
    msg("Karte: " + (e.message ?? e), true);
  } finally {
    off.up = null;
    renderSide();
  }
}

function saveOffline() {
  const r = off.result;
  const a = el("a", { href: URL.createObjectURL(new Blob([r.bytes], { type: "application/octet-stream" })), download: r.name });
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}

function offlineBox() {
  const box = off.area?.box;
  const picking = !!off.area?.pick;
  const kb = (r) => Math.round(r.bytes.length / 1024);
  const cats = el(
    "div",
    { class: "mt-2" },
    el("div", { class: "small fw-semibold mb-1" }, "Inhalt der Karte"),
    ...CATEGORIES.map((c) =>
      el(
        "div",
        { class: "form-check form-check-sm small mb-0" },
        el("input", { class: "form-check-input", type: "checkbox", id: "tk-cat-" + c.key, checked: off.cats.includes(c.key) ? "" : null, disabled: off.busy ? "" : null, onchange: (e) => setCat(c.key, e.target.checked) }),
        el("label", { class: "form-check-label", for: "tk-cat-" + c.key }, c.label),
      ),
    ),
    el("div", { class: "form-text" }, "Mit allen Wegen passen etwa 15 × 15 km auf das Gerät, in Städten weniger. Weniger Haken = größeres Gebiet möglich."),
  );
  const info = box
    ? el("div", { class: "small tk-area-info " + (tooBig(box) ? "text-danger" : "text-muted") }, areaText(box))
    : picking
      ? el("div", { class: "small text-warning-emphasis" }, off.corners.length ? "Ecke 1 ist gesetzt (grüne 1). Jetzt Ecke 2 anklicken." : "Erste Ecke auf der Karte anklicken.")
      : null;
  return card(
    "offline",
    "fa-map",
    "Eigene Offline-Karte erstellen",
    null,
    el("div", { class: "form-text" }, "Gebiet wählen, Karte bauen lassen (höchstens 700 KB), dann direkt aufs Gerät laden oder als Datei speichern."),
    el(
      "div",
      {},
      button(picking ? "Abbrechen" : box ? "Neu wählen" : "Gebiet auf der Karte wählen", picking ? "fa-times" : "fa-vector-square", picking ? "warning" : "outline-primary", () => {
        clearArea();
        if (!picking) {
          off.area = { pick: [] };
          msg("Erste Ecke des Gebiets auf der Karte anklicken.");
        }
        renderSide();
      }, off.busy),
      button("Sichtbaren Ausschnitt nehmen", "fa-crop", "outline-primary", () => {
        const b = map.getBounds(), c = b.getCenter();
        // zu groß: auf die Höchstgröße um die Mitte verkleinern
        const hl = Math.min(MAX_SPAN.lat, b.getNorth() - b.getSouth()) / 2, hw = Math.min(MAX_SPAN.lon, b.getEast() - b.getWest()) / 2;
        setArea([c.lat - hl, c.lng - hw, c.lat + hl, c.lng + hw]);
        if (hl * 2 >= MAX_SPAN.lat || hw * 2 >= MAX_SPAN.lon) msg("Der Ausschnitt war zu groß und wurde auf die Höchstgröße verkleinert. Ecken und Seiten lassen sich verschieben.");
      }, off.busy),
    ),
    info,
    cats,
    box ? button("Gebiet entfernen", "fa-eraser", "outline-secondary", () => (clearArea(), renderSide()), off.busy) : null,
    box ? button(off.busy ? "Wird gebaut …" : "Karte bauen", "fa-cogs", "primary", makeOffline, off.busy || tooBig(box)) : null,
    off.status ? el("div", { class: "small mt-2" }, el("i", { class: "fas fa-spinner fa-spin me-1" }), off.status) : null,
    off.result
      ? el(
          "div",
          { class: "mt-2" },
          el(
            "div",
            { class: "small " + (off.result.fits && !off.result.stale ? "" : "text-danger") },
            off.result.stale
              ? "Inhalt geändert – bitte „Karte bauen“ drücken."
              : off.result.fits
                ? `Fertig: ${off.result.place ? off.result.place + ", " : ""}${kb(off.result)} KB von höchstens 700 KB` + (off.result.tol > 6 ? ` (Linien um ${off.result.tol} m vereinfacht)` : "") + "."
                : `Zu groß: ${kb(off.result)} KB, höchstens 700 KB passen. Gebiet verkleinern oder Haken entfernen.`,
          ),
          !off.result.fits || off.result.stale
            ? null
            :
          off.up
            ? el(
                "div",
                {},
                el("div", { class: "small mt-2" }, `Übertrage … ${Math.round(off.up.sent / 1024)} von ${Math.round(off.up.total / 1024)} KB`),
                el("div", { class: "progress my-1", role: "progressbar", "aria-label": "Fortschritt" }, el("div", { class: "progress-bar", style: `width:${Math.round((100 * off.up.sent) / off.up.total)}%` })),
                button("Abbrechen", "fa-times", "outline-danger", () => (off.up.cancel = true)),
              )
            : link.connected
              ? button("Ins Gerät laden", "fa-upload", "primary", offlineToDevice)
              : el("div", { class: "form-text" }, "Zum Laden ins Gerät oben das Gerät verbinden."),
          off.up || !off.result.fits || off.result.stale ? null : button("Als Datei speichern (.tkm)", "fa-save", "outline-secondary", saveOffline),
        )
      : null,
    link.connected ? devRow(button("Im Gerät löschen", "fa-trash", "outline-danger", mapDeleteDevice, !!off.up)) : null,
    el("div", { class: "form-text" }, "Kartendaten © OpenStreetMap-Mitwirkende (ODbL)."),
  );
}

// ---------- Track (aufgezeichneter Weg) ----------
// Mehrere Tracks im Browser (ab 0.8.5): TRACKS_KEY = { list: [{ key, name, pts: [[lat, lon, zeit_s], …] }], active, hidden }.
// Früher gab es nur einen Track unter TRACK_KEY – er wird beim ersten Laden übernommen.
const TRACK_KEY = "thinkkira-track";
const TRACKS_KEY = "thinkkira-tracks";
const trackKeyOf = (pts) => `t${pts[0][2] || 0}-${pts.length}`;
let tracks = loadTracks(); // { list, active, hidden }
let track = activeTrack();
let trackLayer, trackPos, trackBuf = null, trackIdx = 0, trackTimer, trackCmd = "trk", trackCur = null, trackQueue = null;
// Kommt 15 s lang nichts vom Gerät, aufgeben statt ewig „Wird gelesen …“ zu zeigen
let trackTry = 0, lastDeviceText = 0;
function armTrackTimeout() {
  clearTimeout(trackTimer);
  trackTimer = setTimeout(() => {
    if (trackBuf === null) return;
    if (trackBuf === "" && trackTry++ < 1) {
      link.send(trackCmd); // einmal nachfragen
      return armTrackTimeout();
    }
    const got = trackBuf.length;
    trackBuf = null;
    const alive = Date.now() - lastDeviceText < 20000;
    report(
      "tr",
      got
        ? `Der Track kam nur teilweise an (${got} Zeichen). Bitte nochmal holen.`
        : alive
          ? "Das Gerät antwortet, schickt aber keinen Track. Bitte Gerät neu starten und nochmal versuchen."
          : "Vom Gerät kommt gerade gar keine Antwort. Bitte trennen, neu verbinden und nochmal versuchen.",
      true,
    );
    trackQueue = null;
    renderSide();
  }, 10000);
}

function loadTracks() {
  let t = null;
  try {
    t = JSON.parse(localStorage.getItem(TRACKS_KEY) ?? "null");
  } catch {}
  if (!t || !Array.isArray(t.list)) t = { list: [], active: null, hidden: false };
  t.list = t.list.filter((x) => x && Array.isArray(x.pts) && x.pts.length >= 2);
  try {
    const old = JSON.parse(localStorage.getItem(TRACK_KEY) ?? "null");
    if (old && Array.isArray(old.pts) && old.pts.length >= 2) {
      const key = trackKeyOf(old.pts);
      if (!t.list.some((x) => x.key === key)) t.list.push({ key, name: old.name || "Track", pts: old.pts });
      t.active ??= key;
      localStorage.removeItem(TRACK_KEY);
      localStorage.setItem(TRACKS_KEY, JSON.stringify(t));
    }
  } catch {}
  if (!t.list.some((x) => x.key === t.active)) t.active = t.list.at(-1)?.key ?? null;
  return t;
}
function activeTrack() {
  return tracks.list.find((x) => x.key === tracks.active) ?? null;
}
function saveTracks() {
  try {
    localStorage.setItem(TRACKS_KEY, JSON.stringify({ ...tracks, list: tracks.list.map(({ key, name, pts }) => ({ key, name, pts })) }));
  } catch {
    msg("Der Track ist zu groß, um ihn im Browser zu behalten. Er wird nur bis zum Neuladen angezeigt.", true);
  }
}
// Track wählen (anzeigen) – null = keiner
function selectTrack(key, fit = true) {
  tracks.active = key;
  tracks.hidden = false;
  track = activeTrack();
  trackIdx = 0;
  saveTracks();
  drawTrack(fit);
  renderSide();
}

function parseTrack(text) {
  const doc = new DOMParser().parseFromString(text, "application/xml");
  return [...doc.querySelectorAll("trkpt, rtept")]
    .map((p) => {
      const t = Date.parse(p.querySelector("time")?.textContent ?? "");
      return [parseFloat(p.getAttribute("lat")), parseFloat(p.getAttribute("lon")), isFinite(t) ? Math.round(t / 1000) : 0];
    })
    .filter(([a, b]) => isFinite(a) && isFinite(b) && Math.abs(a) <= 90 && Math.abs(b) <= 180 && (a || b));
}

// Track in die Liste aufnehmen (gleicher Schlüssel = ersetzen) und anzeigen
function setTrack(pts, name = "ThinkKira Track", key = trackKeyOf(pts)) {
  const i = tracks.list.findIndex((x) => x.key === key);
  const t = { key, name, pts };
  if (i >= 0) tracks.list[i] = t;
  else tracks.list.push(t);
  selectTrack(key);
}

function onTrackChunk(chunk) {
  if (chunk === "cleared") {
    if (multiTracks()) requestTrackList(); // Liste im Gerät neu holen (jetzt leer)
    return report("trc", multiTracks() ? "Alle Tracks im Gerät gelöscht." : "Track im Gerät gelöscht.");
  }
  // nur auswerten, wenn hier angefragt (beim Verbinden können alte Antworten aus der Warteschlange des Geräts kommen)
  if (trackBuf === null) return;
  if (!chunk.startsWith("end|")) {
    trackBuf = (trackBuf ?? "") + chunk;
    armTrackTimeout(); // läuft noch: Frist verlängern
    return;
  }
  clearTimeout(trackTimer);
  const cur = trackCur;
  trackCur = null;
  const pts = (trackBuf ?? "")
    .split("\n")
    .filter(Boolean)
    .map((l) => l.split(",").map(Number))
    .filter((p) => p.length >= 2 && (p[0] || p[1]))
    .map(([a, b, t]) => [a * 1e-7, b * 1e-7, t || 0]);
  trackBuf = null;
  if (pts.length >= 2) {
    const lab = cur ? trackLabel(cur).split(" · ")[0] : "";
    const name = cur ? (cur.start ? "Track " + lab : lab) : "ThinkKira Track " + new Date((pts[0][2] || Date.now() / 1000) * 1000).toLocaleDateString("de-DE");
    setTrack(pts, name, cur ? `dev-${cur.id}-${cur.start}` : trackKeyOf(pts));
  }
  if (trackQueue) {
    if (pts.length >= 2) trackQueue.got++;
    if (trackQueue.ids.length) return fetchDeviceTrack(trackQueue.ids.shift());
    const n = trackQueue.got;
    trackQueue = null;
    report("tr", n ? `${n} Tracks vom Gerät geholt.` : "Kein Track im Gerät.");
    return renderSide();
  }
  if (pts.length < 2) {
    report("tr", pts.length ? "Im Track ist erst ein Punkt." : "Kein Track im Gerät.", !bulk);
    return renderSide();
  }
  report("tr", `${pts.length} Track-Punkte vom Gerät geholt.`);
}

// einen Track des Geräts holen (ab 0.8.3)
function fetchDeviceTrack(id) {
  trackCur = devTracks?.find((t) => t.id === id) ?? null;
  trackBuf = "";
  trackTry = 0;
  trackCmd = "trk|" + id;
  link.send(trackCmd);
  armTrackTimeout();
  renderSide();
}
// alle Tracks des Geräts holen, ältester zuerst (der neueste ist danach gewählt)
function fetchAllDeviceTracks() {
  if (!devTracks?.length) return;
  trackQueue = { ids: devTracks.map((t) => t.id).reverse(), got: 0 };
  fetchDeviceTrack(trackQueue.ids.shift());
}

const dist = (a, b) => {
  const R = 6371000, r = Math.PI / 180;
  const dLa = (b[0] - a[0]) * r, dLo = (b[1] - a[1]) * r;
  const h = Math.sin(dLa / 2) ** 2 + Math.cos(a[0] * r) * Math.cos(b[0] * r) * Math.sin(dLo / 2) ** 2;
  return 2 * R * Math.asin(Math.sqrt(h));
};
// Strecke vom Start bis zu jedem Punkt (Meter)
const cumDist = (pts) => pts.reduce((acc, p, i) => (acc.push(i ? acc[i - 1] + dist(pts[i - 1], p) : 0), acc), []);
const fmtKm = (m) => (m < 1000 ? Math.round(m) + " m" : (m / 1000).toFixed(m < 10000 ? 2 : 1).replace(".", ",") + " km");
const fmtDur = (s) => (s >= 3600 ? `${Math.floor(s / 3600)} h ${String(Math.floor((s % 3600) / 60)).padStart(2, "0")} min` : `${Math.max(0, Math.round(s / 60))} min`);
const fmtTime = (t) => (t ? new Date(t * 1000).toLocaleString("de-DE", { day: "2-digit", month: "2-digit", hour: "2-digit", minute: "2-digit", second: "2-digit" }) : "ohne Zeit");

const flag = (txt, color) =>
  L.divIcon({ className: "", html: `<div style="padding:1px 6px;border-radius:10px;background:${color};color:#fff;font-weight:bold;font-size:12px;border:2px solid #fff;box-shadow:0 0 3px #000;white-space:nowrap">${txt}</div>`, iconSize: null, iconAnchor: [10, 10] });

// Geschätztes Tempo am Punkt i (km/h): Strecke durch Zeit über bis zu 2 Punkte davor und danach (glättet GPS-Zittern).
// null = keine Zeiten. Das Gerät speichert höchstens alle 10 s einen Punkt und nur nach ≥ 10 m.
function speedAt(i, cd = track.cum, pts = track.pts) {
  const a = Math.max(0, i - 2), b = Math.min(pts.length - 1, i + 2);
  const dt = pts[b][2] - pts[a][2];
  return pts[a][2] && pts[b][2] && dt > 0 ? ((cd[b] - cd[a]) / dt) * 3.6 : null;
}
const fmtKmh = (v) => v.toFixed(1).replace(".", ",") + " km/h";
// Kennzahlen: Bewegungszeit (Abschnitte ab 1 km/h und ohne Lücke über 5 min), Ø in Bewegung, Höchsttempo (geglättet)
function trackStats(pts, cd) {
  let moving = 0, movedM = 0, vmax = 0;
  for (let i = 1; i < pts.length; i++) {
    const dt = pts[i][2] - pts[i - 1][2], dm = cd[i] - cd[i - 1];
    if (!pts[i][2] || !pts[i - 1][2] || dt <= 0) continue;
    if (dt <= 300 && (dm / dt) * 3.6 >= 1) {
      moving += dt;
      movedM += dm;
    }
  }
  for (let i = 0; i < pts.length; i++) vmax = Math.max(vmax, speedAt(i, cd, pts) ?? 0);
  return { moving, avg: moving ? (movedM / moving) * 3.6 : 0, vmax };
}

function pointInfo(i) {
  const p = track.pts[i], cd = track.cum;
  const t0 = track.pts[0][2];
  const v = speedAt(i);
  const prev = i ? track.pts[i - 1] : null;
  const leg = prev ? `<br>vom vorigen Punkt: ${fmtKm(cd[i] - cd[i - 1])}${p[2] && prev[2] && p[2] > prev[2] ? ` in ${p[2] - prev[2]} s` : ""}` : "";
  return `Punkt ${i + 1} von ${track.pts.length}<br>${fmtTime(p[2])}${p[2] && t0 ? " · nach " + fmtDur(p[2] - t0) : ""}<br>${fmtKm(cd[i])} ab Start${v !== null ? `<br>Tempo hier ca. ${fmtKmh(v)} (geschätzt)` : ""}${leg}`;
}

function drawTrack(fit = false) {
  trackLayer?.remove();
  trackLayer = null;
  trackPos = null;
  if (!track || tracks.hidden || !map) return;
  track.cum = cumDist(track.pts);
  const ll = track.pts.map((p) => [p[0], p[1]]);
  trackLayer = L.layerGroup().addTo(map);
  L.polyline(ll, { color: "#fff", weight: 8, opacity: 0.8, interactive: false }).addTo(trackLayer);
  const line = L.polyline(ll, { color: "#6f42c1", weight: 4, bubblingMouseEvents: false }).addTo(trackLayer);
  // jeder aufgezeichnete Punkt als kleiner Kreis (bei sehr vielen Punkten nur die Linie)
  if (track.pts.length <= 3000)
    ll.forEach((p, i) => L.circleMarker(p, { radius: 3, color: "#6f42c1", weight: 1, fillColor: "#fff", fillOpacity: 1, bubblingMouseEvents: false }).bindTooltip(() => pointInfo(i)).on("click", () => showTrackPoint(i)).addTo(trackLayer));
  line.on("mousemove", (e) => {
    let best = 0, bd = Infinity;
    track.pts.forEach((p, i) => {
      const d = (p[0] - e.latlng.lat) ** 2 + (p[1] - e.latlng.lng) ** 2;
      if (d < bd) (bd = d), (best = i);
    });
    line.bindTooltip(pointInfo(best), { sticky: true }).openTooltip(e.latlng);
  });
  L.marker(ll[0], { icon: flag("Start", "#198754"), interactive: false }).addTo(trackLayer);
  L.marker(ll[ll.length - 1], { icon: flag("Ende", "#dc3545"), interactive: false }).addTo(trackLayer);
  trackPos = L.circleMarker(ll[trackIdx] ?? ll[0], { radius: 8, color: "#fd7e14", weight: 3, fillColor: "#fff", fillOpacity: 1, interactive: false });
  if (trackIdx) trackPos.addTo(trackLayer);
  if (fit) map.fitBounds(line.getBounds(), { padding: [30, 30], maxZoom: 17 });
}

function showTrackPoint(i, pan = false) {
  trackIdx = i;
  if (!trackPos) return;
  trackPos.setLatLng([track.pts[i][0], track.pts[i][1]]);
  if (!trackLayer.hasLayer(trackPos)) trackPos.addTo(trackLayer);
  if (pan) map.panTo(trackPos.getLatLng(), { animate: false });
  const out = root.querySelector(".tk-trk-pos");
  if (out) out.innerHTML = pointInfo(i);
  const sl = root.querySelector(".tk-trk-slider");
  if (sl && +sl.value !== i) sl.value = String(i);
}

function saveTrackGpx() {
  const seg = track.pts.map(([a, b, t]) => `    <trkpt lat="${a.toFixed(7)}" lon="${b.toFixed(7)}">${t ? `<time>${new Date(t * 1000).toISOString()}</time>` : ""}</trkpt>`).join("\n");
  const esc = (x) => String(x).replace(/[<>&]/g, (c) => ({ "<": "&lt;", ">": "&gt;", "&": "&amp;" })[c]);
  const gpx = `<?xml version="1.0" encoding="UTF-8"?>\n<gpx version="1.1" creator="ThinkKira" xmlns="http://www.topografix.com/GPX/1/1">\n<trk><name>${esc(track.name)}</name><trkseg>\n${seg}\n</trkseg></trk>\n</gpx>\n`;
  const file = "thinkkira-" + String(track.name).replace(/[^\w.-]+/g, "-").replace(/-+/g, "-").toLowerCase() + ".gpx";
  const a = el("a", { href: URL.createObjectURL(new Blob([gpx], { type: "application/gpx+xml" })), download: file });
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}

// Tracks im Gerät (ab 0.8.3 bis zu 5): tk|id|start|punkte|läuft … tk|end
let devTracks = null, devTrackBuf = [], devTrackPick = null;
function onTrackList(f) {
  if (f[1] !== "end") return void devTrackBuf.push({ id: +f[1], start: +f[2], points: +f[3], running: f[4] === "1" });
  devTracks = devTrackBuf.reverse(); // neuester oben
  devTrackBuf = [];
  if (!devTracks.some((t) => t.id === devTrackPick)) devTrackPick = devTracks[0]?.id ?? null;
  renderSide();
}
const multiTracks = () => link.connected && versionAtLeast(live.version, "0.8.3");
function requestTrackList() {
  if (!multiTracks()) return;
  devTrackBuf = [];
  link.send("tls");
}
// Startzeit vom Gerät ist schon Ortszeit → als UTC formatieren
const trackLabel = (t) =>
  (t.start ? new Date(t.start * 1000).toLocaleString("de-DE", { timeZone: "UTC", day: "2-digit", month: "2-digit", hour: "2-digit", minute: "2-digit" }) : "Track " + t.id) +
  ` · ${t.points} Punkte` + (t.running ? " · läuft" : "");
function deviceTracksBox() {
  if (!multiTracks()) return null;
  if (!devTracks) return el("div", { class: "mt-2" }, button("Liste vom Gerät holen", "fa-list", "outline-primary", requestTrackList));
  // Aufzeichnung am Gerät starten/beenden (ThinkKiraGAT: tron/troff, Antwort ist die Track-Liste)
  const running = devTracks.some((t) => t.running);
  const rec = button(running ? "Aufzeichnung am Gerät beenden" : "Aufzeichnung am Gerät starten", running ? "fa-stop" : "fa-circle", running ? "outline-danger" : "outline-success", () => {
    devTrackBuf = [];
    link.send(running ? "troff" : "tron");
  });
  if (!devTracks.length) return el("div", { class: "mt-2" }, el("div", { class: "form-text" }, "Im Gerät sind keine Tracks gespeichert."), rec);
  const sel = el("select", { class: "form-select form-select-sm", "aria-label": "Track im Gerät", onchange: (e) => (devTrackPick = +e.target.value) });
  for (const t of devTracks) sel.append(el("option", { value: String(t.id) }, trackLabel(t)));
  sel.value = String(devTrackPick);
  return el(
    "div",
    { class: "mt-2" },
    el("div", { class: "small fw-semibold mb-1" }, `Tracks im Gerät (${devTracks.length} von 5)`),
    sel,
    button("Alle vom Gerät holen", "fa-download", "outline-primary", fetchAllDeviceTracks, trackBuf !== null),
    button("Ausgewählten vom Gerät holen", "fa-download", "outline-primary", () => fetchDeviceTrack(devTrackPick), trackBuf !== null),
    button("Ausgewählten im Gerät löschen", "fa-trash", "outline-danger", () => {
      const t = devTracks.find((x) => x.id === devTrackPick);
      if (t && confirm(`Track „${trackLabel(t)}“ im Gerät löschen?`)) link.send("trc|" + t.id);
    }),
    button("Alle im Gerät löschen", "fa-trash", "outline-danger", () => {
      if (confirm(`Alle Tracks im Gerät löschen (${devTracks.length})? Das lässt sich nicht rückgängig machen. Hier im Browser bleiben sie erhalten.`)) link.send("trc");
    }),
    rec,
  );
}

// Auswahl der Tracks im Browser: wechseln, ein-/ausblenden, löschen
function trackPicker() {
  const sel = el("select", { class: "form-select form-select-sm", "aria-label": "Track wählen", onchange: (e) => selectTrack(e.target.value) });
  for (const t of [...tracks.list].reverse()) sel.append(el("option", { value: t.key }, `${t.name} · ${t.pts.length} Punkte`));
  sel.value = tracks.active ?? "";
  return el(
    "div",
    { class: "mb-2" },
    el("div", { class: "small fw-semibold mb-1" }, `Tracks hier im Browser (${tracks.list.length})`),
    sel,
    tracks.hidden
      ? button("Einblenden", "fa-eye", "outline-secondary", () => selectTrack(tracks.active))
      : button("Ausblenden", "fa-eye-slash", "outline-secondary", () => {
          tracks.hidden = true;
          saveTracks();
          drawTrack();
          renderSide();
        }),
    button("Im Browser löschen", "fa-trash", "outline-danger", () => {
      if (!track || !confirm(`Track „${track.name}“ hier im Browser löschen? Im Gerät bleibt er erhalten.`)) return;
      tracks.list = tracks.list.filter((x) => x.key !== track.key);
      selectTrack(tracks.list.at(-1)?.key ?? null, false);
    }),
  );
}

function trackBox() {
  if (!track)
    return card(
      "track",
      "fa-route",
      "Track (aufgezeichneter Weg)",
      null,
      el("div", { class: "form-text" }, "Noch kein Track. Vom Gerät holen: unten „Alle vom Gerät holen“ oder oben „Alles vom Gerät holen“. Oder eine GPX-Datei mit Track bei Wegpunkte über „Datei laden (GPX)“ öffnen."),
      devRow(deviceTracksBox()),
    );
  const pts = track.pts, n = pts.length, cd = track.cum ?? cumDist(pts);
  const t0 = pts[0][2], t1 = pts[n - 1][2];
  const dur = t0 && t1 > t0 ? t1 - t0 : 0;
  const st = trackStats(pts, cd);
  const slider = el("input", { type: "range", class: "form-range tk-trk-slider", min: "0", max: String(n - 1), value: String(trackIdx), "aria-label": "Punkt im Track wählen" });
  slider.addEventListener("input", () => showTrackPoint(+slider.value, true));
  const pos = el("div", { class: "small tk-trk-pos" }, "Regler bewegen oder auf die Linie bzw. einen Punkt zeigen, um Zeit und Strecke zu sehen.");
  if (trackIdx && track.cum) pos.innerHTML = pointInfo(trackIdx);
  return card(
    "track",
    "fa-route",
    "Track (aufgezeichneter Weg)",
    el("span", { class: "badge text-bg-primary" }, tracks.list.length > 1 ? tracks.list.length + " Tracks" : n + " Punkte"),
    trackPicker(),
    el(
      "div",
      { class: "small text-muted" },
      `${n} Punkte · ${fmtKm(cd[n - 1])}` + (dur ? ` · ${fmtDur(dur)} · Ø ${fmtKmh((cd[n - 1] / dur) * 3.6)}` : ""),
      t0 ? el("br") : null,
      t0 ? `${fmtTime(t0)} bis ${fmtTime(t1)}` : null,
      st.moving ? el("br") : null,
      st.moving ? `In Bewegung ${fmtDur(st.moving)} · Ø ${fmtKmh(st.avg)} · schnellstens ca. ${fmtKmh(st.vmax)}` : null,
      dur ? el("div", { class: "form-text mt-0" }, "Tempo geschätzt aus Strecke und Zeit zwischen den Punkten (Luftlinie, Punkt alle ≥ 10 s und ≥ 10 m)") : null,
    ),
    el("label", { class: "form-label small mt-2 mb-0" }, "Weg abfahren (Regler):"),
    slider,
    pos,
    el(
      "div",
      {},
      button("Auf der Karte zeigen", "fa-expand", "outline-secondary", () => selectTrack(tracks.active)),
      button("Als Datei speichern (GPX)", "fa-save", "outline-primary", saveTrackGpx),
    ),
    devRow(deviceTracksBox()),
  );
}

// ---------- Route planen ----------
// Mehrere Routen mit Namen. Punkte in Reihenfolge; das Gerät führt Punkt für Punkt in Luftlinie hin und schaltet am Punkt weiter.
// Gerät ab 0.7.9: bis 12 Routen mit Namen; 0.7.7–0.7.8: nur eine Route.
const ROUTES_KEY = "thinkkira-routes";
const ROUTE_MAX = 40;
const ROUTES_MAX = 12;
let routes = loadRoutes(); // { name, pts: { name, lat, lon }[] }[]
let routeSel = Math.min(+(localStorage.getItem(ROUTES_KEY + "-sel") ?? 0) || 0, routes.length - 1);
let route = routes[routeSel].pts; // Punkte der gewählten Route
let routePlan = false; // Klick auf die Karte setzt Routenpunkte statt Wegpunkte
let routeLayer, routeBuf = null, routeBusy = false, routeQueue = [], routeSent = 0;
const rName = (n) => String(n ?? "").replace(/[|\n\r]/g, " ").replace(/^#+/, "").trim().slice(0, NAME_MAX);
function cleanPts(r) {
  return Array.isArray(r) ? r.filter((p) => isFinite(p?.lat) && isFinite(p?.lon)).slice(0, ROUTE_MAX) : [];
}
function loadRoutes() {
  let list = [];
  try {
    const r = JSON.parse(localStorage.getItem(ROUTES_KEY) ?? "null");
    if (Array.isArray(r)) list = r.filter((x) => x && typeof x.name === "string").map((x) => ({ name: rName(x.name) || "Route", pts: cleanPts(x.pts) }));
    else {
      const old = cleanPts(JSON.parse(localStorage.getItem("thinkkira-route") ?? "[]")); // bis 0.7.8: eine Route
      if (old.length) list = [{ name: "Route", pts: old }];
    }
  } catch {}
  return list.length ? list.slice(0, ROUTES_MAX) : [{ name: "Route 1", pts: [] }];
}
function saveRoute() {
  localStorage.setItem(ROUTES_KEY, JSON.stringify(routes));
  localStorage.setItem(ROUTES_KEY + "-sel", String(routeSel));
}
function selectRoute(i) {
  routeSel = Math.max(0, Math.min(i, routes.length - 1));
  route = routes[routeSel].pts;
  saveRoute();
  drawRoute();
  fitRoute();
  renderSide();
}
function uniqueRouteName(base) {
  let n = rName(base) || "Route";
  for (let i = 2; routes.some((r) => r.name === n); i++) n = `${rName(base).slice(0, NAME_MAX - 3)} ${i}`;
  return n;
}
const routeLen = () => route.reduce((m, p, i) => m + (i ? dist([route[i - 1].lat, route[i - 1].lon], [p.lat, p.lon]) : 0), 0);
const routeIcon = (n) => L.divIcon({ className: "", html: `<div style="background:#6f42c1;color:#fff;border:2px solid #fff;border-radius:50%;width:24px;height:24px;line-height:20px;text-align:center;font:bold 12px sans-serif;box-shadow:0 0 3px #000">${n}</div>`, iconSize: [24, 24], iconAnchor: [12, 12] });
function drawRoute() {
  routeLayer?.remove();
  if (!route.length) return;
  routeLayer = L.layerGroup().addTo(map);
  if (route.length > 1) L.polyline(route.map((p) => [p.lat, p.lon]), { color: "#6f42c1", weight: 4, dashArray: "8 6" }).addTo(routeLayer);
  route.forEach((p, i) => {
    const m = L.marker([p.lat, p.lon], { icon: routeIcon(i + 1), draggable: true, title: `${i + 1}. ${p.name} – ziehen zum Verschieben` }).addTo(routeLayer);
    m.on("dragend", () => {
      const ll = m.getLatLng();
      p.lat = +ll.lat.toFixed(7);
      p.lon = +ll.lng.toFixed(7);
      saveRoute();
      drawRoute();
      renderSide();
    });
  });
}
function routeClick(ll) {
  if (!routePlan) return false;
  if (route.length >= ROUTE_MAX) {
    msg(`Mehr als ${ROUTE_MAX} Punkte kann das Gerät nicht speichern.`, true);
    return true;
  }
  route.push({ name: "Punkt " + (route.length + 1), lat: +ll.lat.toFixed(7), lon: +ll.lng.toFixed(7) });
  saveRoute();
  drawRoute();
  renderSide();
  return true;
}
const multiRoutes = () => versionAtLeast(live.version, "0.7.9");
function sendRoute(r) {
  link.send(multiRoutes() ? `rtb|${rName(r.name)}` : "rtb");
  for (const p of r.pts) link.send(`rta|${cleanName(p.name)}|${Math.round(p.lat * 1e7)}|${Math.round(p.lon * 1e7)}`);
  link.send("rte");
}
let routeTimer;
function routeWait() {
  clearTimeout(routeTimer);
  routeTimer = setTimeout(() => {
    if (!routeBusy) return;
    routeBusy = false;
    routeQueue = [];
    report("rt", "Das Gerät hat das Speichern der Route nicht bestätigt. Bitte nochmal versuchen.", true);
    renderSide();
  }, 20000);
}
// Alle Routen mit Punkten nacheinander (je eine Bestätigung R|ok abwarten); Geräte vor 0.7.9 kennen nur eine Route
function routeUpload() {
  routeQueue = (multiRoutes() ? routes : [routes[routeSel]]).filter((r) => r.pts.length);
  if (!routeQueue.length) return report("rt", "Keine Route zum Hochladen.");
  routeSent = routeQueue.length;
  routeBusy = true;
  renderSide();
  sendRoute(routeQueue[0]);
  routeWait();
}
function onRouteText(f) {
  if (f[1] === "ok") {
    const done = routeQueue.shift();
    if (routeQueue.length) {
      sendRoute(routeQueue[0]);
      routeWait();
      return;
    }
    routeBusy = false;
    clearTimeout(routeTimer);
    const nRoutes = (n) => (+n === 1 ? "1 Route" : `${n} Routen`);
    if (done) {
      const what = routeSent > 1 ? `${routeSent} Routen` : `„${done.name}“`;
      const onDev = f[3] ? ` Auf dem Gerät: ${nRoutes(f[3])}.` : "";
      report("rt", `${what} aufs Gerät geladen.${onDev}` + (bulk ? "" : " Am Gerät: Seite „Navi“ → Mitte (Menü) → „Route abfahren“."));
    } else if (f[2] === "0") report("rtd", +f[3] ? `Route auf dem Gerät gelöscht. Noch ${nRoutes(f[3])}.` : "Routen auf dem Gerät gelöscht.");
  } else if (f[1] === "end") {
    if (routeBuf === null) return;
    const got = routeBuf.filter((r) => r.pts.length);
    if (got.length) {
      for (const r of got) {
        const i = routes.findIndex((x) => x.name === r.name);
        if (i >= 0) routes[i].pts = r.pts;
        else if (routes.length < ROUTES_MAX) {
          if (routes.length === 1 && !routes[0].pts.length) routes[0] = r; // leere Start-Route ersetzen
          else routes.push(r);
        }
      }
      routeSel = Math.max(0, routes.findIndex((x) => x.name === got[0].name));
      route = routes[routeSel].pts;
      saveRoute();
      drawRoute();
      fitRoute();
      report("rt", got.length === 1 ? `Route „${got[0].name}“ mit ${got[0].pts.length} Punkten vom Gerät geholt.` : `${got.length} Routen vom Gerät geholt.`);
    } else report("rt", "Keine Route auf dem Gerät.", !bulk);
    routeBuf = null;
  } else if (routeBuf !== null) {
    if (f[1] === "#") routeBuf.push({ name: rName(f[2]) || "Route", pts: [] });
    else {
      if (!routeBuf.length) routeBuf.push({ name: "Route", pts: [] }); // Gerät bis 0.7.8: Route ohne Namen
      routeBuf.at(-1).pts.push({ name: f[1], lat: +f[2] * 1e-7, lon: +f[3] * 1e-7 });
    }
  }
  renderSide();
}
function fitRoute() {
  if (route.length) map.fitBounds(L.latLngBounds(route.map((p) => [p.lat, p.lon])).pad(0.2));
}
const xmlEsc = (t) => String(t).replace(/[<&>"]/g, "");
function saveRoutesGpx() {
  const list = routes.filter((r) => r.pts.length);
  if (!list.length) return msg("Es gibt noch keine Route mit Punkten.", true);
  const body = list
    .map((r) => `<rte><name>${xmlEsc(r.name)}</name>\n` + r.pts.map((p) => `  <rtept lat="${p.lat.toFixed(7)}" lon="${p.lon.toFixed(7)}"><name>${xmlEsc(p.name)}</name></rtept>`).join("\n") + "\n</rte>")
    .join("\n");
  const a = el("a", {
    href: URL.createObjectURL(new Blob([`<?xml version="1.0" encoding="UTF-8"?>\n<gpx version="1.1" creator="ThinkKira" xmlns="http://www.topografix.com/GPX/1/1">\n${body}\n</gpx>\n`], { type: "application/gpx+xml" })),
    download: list.length === 1 ? `thinkkira-${list[0].name.replace(/[^\w-]+/g, "_")}.gpx` : "thinkkira-routen.gpx",
  });
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(a.href), 5000);
}
// GPX mit <rte> (Routen) einlesen; gleichnamige Routen werden ersetzt
function loadRoutesGpx() {
  const inp = el("input", { type: "file", accept: ".gpx,application/gpx+xml,application/xml" });
  inp.addEventListener("change", async () => {
    const f = inp.files[0];
    if (!f) return;
    const doc = new DOMParser().parseFromString(await f.text(), "application/xml");
    if (doc.querySelector("parsererror")) return msg("Die Datei ist keine gültige GPX-Datei.", true);
    const got = [...doc.querySelectorAll("rte")]
      .map((r, i) => ({
        name: rName(r.querySelector(":scope > name")?.textContent) || rName(f.name.replace(/\.gpx$/i, "")) || `Route ${i + 1}`,
        pts: cleanPts(
          [...r.querySelectorAll("rtept")].map((p, k) => ({ name: cleanName(p.querySelector("name")?.textContent || "Punkt " + (k + 1)), lat: parseFloat(p.getAttribute("lat")), lon: parseFloat(p.getAttribute("lon")) })),
        ),
      }))
      .filter((r) => r.pts.length);
    if (!got.length) return msg("In der Datei ist keine Route (GPX mit <rte>).", true);
    let n = 0;
    for (const r of got) {
      const i = routes.findIndex((x) => x.name === r.name);
      if (i >= 0) routes[i].pts = r.pts;
      else if (routes.length === 1 && !routes[0].pts.length) routes[0] = r;
      else if (routes.length < ROUTES_MAX) routes.push(r);
      else continue;
      n++;
    }
    selectRoute(Math.max(0, routes.findIndex((x) => x.name === got[0].name)));
    msg(n === got.length ? `${n} Route${n === 1 ? "" : "n"} aus der Datei geladen.` : `${n} von ${got.length} Routen geladen (höchstens ${ROUTES_MAX}).`, n < got.length);
  });
  inp.click();
}
function routeRow(p, i) {
  const name = el("input", { type: "text", class: "form-control form-control-sm", value: p.name, maxlength: String(NAME_MAX), "aria-label": `Name von Punkt ${i + 1}` });
  name.addEventListener("input", () => {
    p.name = cleanName(name.value);
    saveRoute();
  });
  const move = (d) => () => {
    route.splice(i + d, 0, route.splice(i, 1)[0]);
    saveRoute();
    drawRoute();
    renderSide();
  };
  const legM = i ? dist([route[i - 1].lat, route[i - 1].lon], [p.lat, p.lon]) : 0;
  return el(
    "li",
    { class: "list-group-item px-2 py-1" },
    el(
      "div",
      { class: "d-flex gap-1 align-items-center" },
      el("span", { class: "badge rounded-pill", style: "background:#6f42c1" }, String(i + 1)),
      name,
      el("button", { type: "button", class: "btn btn-sm btn-light", title: "Nach oben", "aria-label": "Nach oben", onclick: move(-1), disabled: i ? null : "" }, el("i", { class: "fas fa-arrow-up" })),
      el("button", { type: "button", class: "btn btn-sm btn-light", title: "Nach unten", "aria-label": "Nach unten", onclick: move(1), disabled: i < route.length - 1 ? null : "" }, el("i", { class: "fas fa-arrow-down" })),
      el(
        "button",
        {
          type: "button",
          class: "btn btn-sm btn-light",
          title: "Entfernen",
          "aria-label": "Entfernen",
          onclick: () => {
            route.splice(i, 1);
            saveRoute();
            drawRoute();
            renderSide();
          },
        },
        el("i", { class: "fas fa-trash" }),
      ),
    ),
    i ? el("div", { class: "small text-muted" }, `${fmtKm(legM)} ab Punkt ${i}`) : null,
  );
}
function routePicker() {
  const sel = el(
    "select",
    { class: "form-select form-select-sm", "aria-label": "Route wählen", onchange: (e) => selectRoute(+e.target.value) },
    ...routes.map((r, i) => el("option", { value: String(i), selected: i === routeSel ? "" : null }, `${r.name} (${r.pts.length})`)),
  );
  const name = el("input", { type: "text", class: "form-control form-control-sm", value: routes[routeSel].name, maxlength: String(NAME_MAX), "aria-label": "Name der Route", placeholder: "Name der Route" });
  name.addEventListener("change", () => {
    const n = rName(name.value);
    if (!n || routes.some((r, i) => i !== routeSel && r.name === n)) {
      msg(n ? `Es gibt schon eine Route „${n}“.` : "Die Route braucht einen Namen.", true);
      name.value = routes[routeSel].name;
      return;
    }
    routes[routeSel].name = n;
    saveRoute();
    renderSide();
  });
  return el(
    "div",
    { class: "mt-1" },
    el(
      "div",
      { class: "d-flex gap-1" },
      sel,
      el(
        "button",
        {
          type: "button",
          class: "btn btn-sm btn-outline-secondary text-nowrap",
          title: "Neue Route",
          disabled: routes.length >= ROUTES_MAX ? "" : null,
          onclick: () => {
            routes.push({ name: uniqueRouteName(`Route ${routes.length + 1}`), pts: [] });
            routePlan = true;
            selectRoute(routes.length - 1);
          },
        },
        el("i", { class: "fas fa-plus" }),
        " Neu",
      ),
      el(
        "button",
        {
          type: "button",
          class: "btn btn-sm btn-outline-danger",
          title: "Route hier löschen",
          "aria-label": "Route hier löschen",
          onclick: () => {
            if (routes[routeSel].pts.length && !confirm(`Route „${routes[routeSel].name}“ hier im Browser löschen?`)) return;
            routes.splice(routeSel, 1);
            if (!routes.length) routes.push({ name: "Route 1", pts: [] });
            selectRoute(Math.min(routeSel, routes.length - 1));
          },
        },
        el("i", { class: "fas fa-trash" }),
      ),
    ),
    el("div", { class: "input-group input-group-sm mt-1" }, el("span", { class: "input-group-text" }, "Name"), name),
  );
}
function routeBox() {
  const connected = link.connected;
  const canDev = connected && versionAtLeast(live.version, "0.7.7");
  return card(
    "route",
    "fa-map-signs",
    "Route planen",
    route.length ? el("span", { class: "badge", style: "background:#6f42c1" }, `${route.length} · ${fmtKm(routeLen())}`) : null,
    routePicker(),
    // Planen
    el(
      "div",
      { class: "d-flex align-items-center gap-2 mt-2" },
      el(
        "div",
        { class: "form-check form-switch mb-0" },
        el("input", {
          type: "checkbox",
          class: "form-check-input",
          id: "tk-route-plan",
          checked: routePlan ? "" : null,
          onchange: (e) => {
            routePlan = e.target.checked;
            renderSide();
          },
        }),
        el("label", { class: "form-check-label small", for: "tk-route-plan" }, "Punkte auf der Karte setzen"),
      ),
      el("i", { class: "fas fa-info-circle text-muted", title: "Das Gerät führt Punkt für Punkt in Luftlinie hin, nicht entlang von Wegen, und schaltet am Punkt automatisch zum nächsten. Punkte deshalb an Abzweigungen setzen." }),
    ),
    routePlan ? el("div", { class: "form-text mt-0" }, "Auf die Karte klicken – oder Karte verschieben und „Punkt hier setzen“ (Fadenkreuz in der Kartenmitte).") : null,
    el(
      "div",
      {},
      button("Als Datei speichern (GPX)", "fa-save", "outline-primary", saveRoutesGpx, !routes.some((r) => r.pts.length)),
      button("Datei laden (GPX)", "fa-folder-open", "outline-secondary", loadRoutesGpx),
      button("Wegpunkte übernehmen", "fa-plus", "outline-secondary", () => {
        const n = Math.min(wps.length, ROUTE_MAX - route.length);
        for (const w of wps.slice(0, n)) route.push({ name: w.name, lat: w.lat, lon: w.lon });
        saveRoute();
        drawRoute();
        renderSide();
        if (n < wps.length) msg(`Nur ${n} Wegpunkte übernommen: eine Route hat höchstens ${ROUTE_MAX} Punkte.`, true);
      }, !wps.length || route.length >= ROUTE_MAX),
      button("Punkte im Browser löschen", "fa-eraser", "outline-danger", () => {
        if (!confirm(`Alle Punkte der Route „${routes[routeSel].name}“ hier im Browser entfernen?`)) return;
        route.length = 0;
        saveRoute();
        drawRoute();
        renderSide();
      }, !route.length),
    ),
    canDev
      ? devRow(
          button(routeBusy ? "Wird gelesen …" : "Vom Gerät holen", "fa-download", "outline-primary", routesFromDevice, busyNow()),
          button(routeBusy ? "Lädt …" : "Ins Gerät laden", "fa-upload", "primary", routeUpload, busyNow() || !routes.some((r) => r.pts.length)),
          button("Im Gerät löschen", "fa-trash", "outline-danger", routesDeleteDevice, busyNow()),
        )
      : !connected
        ? devRow()
        : null,
    connected && !canDev ? el("div", { class: "form-text text-danger" }, "Routen kann das Gerät ab ThinkKiraGAT 0.8.0. Bitte zuerst im Loader aktualisieren.") : null,
    canDev && !multiRoutes() ? el("div", { class: "form-text" }, "Dieses Gerät speichert nur eine Route. Mehrere Routen mit Namen ab ThinkKiraGAT 0.8.0.") : null,
    route.length ? el("ul", { class: "list-group mt-2", style: "max-height:40vh;overflow:auto" }, ...route.map(routeRow)) : el("div", { class: "form-text" }, "Schalter „Punkte auf der Karte setzen“ einschalten und nacheinander auf die Karte klicken."),
  );
}

// ---------- Oberfläche ----------
// Aufklappbare Bereiche: beim Öffnen der Seite alle zugeklappt; was aufgeklappt wird, gilt bis zum Neuladen
const folded = new Set(["wps", "route", "track", "offline"]);
function card(id, ic, title, badge, ...body) {
  const closed = folded.has(id);
  const head = el(
    "button",
    {
      type: "button",
      class: "btn btn-link p-0 text-start text-decoration-none fw-bold w-100 d-flex align-items-center gap-1",
      style: "color:inherit",
      "aria-expanded": closed ? "false" : "true",
      onclick: () => {
        closed ? folded.delete(id) : folded.add(id);
        renderSide();
      },
    },
    el("i", { class: "fas " + ic + " me-1" }),
    el("span", { class: "flex-grow-1" }, title),
    badge ?? null,
    el("i", { class: "fas " + (closed ? "fa-chevron-down" : "fa-chevron-up") + " small text-muted" }),
  );
  return el("div", { class: "card card-body mb-3 py-2" }, head, ...(closed ? [] : body.filter(Boolean)));
}

const msg = (text, bad = false) => showMsg(text, bad);

const button = (text, ic, kind, onclick, disabled = false) =>
  el("button", { type: "button", class: "btn btn-sm btn-" + kind + " me-2 mt-2", onclick, disabled: disabled ? "" : null }, el("i", { class: "fas " + ic + " me-1" }), text);

// Bereich „Im Gerät“ (nur verbunden): überall gleiche Knöpfe „Vom Gerät holen“, „Ins Gerät laden“, „Im Gerät löschen“
const oldText = () =>
  `Auf dem Gerät läuft noch ThinkKiraGAT ${live.oldVersion ?? "(ältere Version)"}. Karte & Wegpunkte braucht ThinkKiraGAT ab 0.8.0: bitte im Loader die neueste Firmware aufspielen und danach neu verbinden.`;
const oldBox = () => el("div", { class: "alert alert-warning small mt-2 mb-0" }, oldText());
const busyNow = () => live.uploading || routeBusy || trackBuf !== null || !!bulk;
function devRow(...buttons) {
  if (!link.connected) return el("div", { class: "form-text mt-2" }, "Zum Austausch mit dem Gerät oben verbinden.");
  if (live.old) return oldBox();
  return el("div", { class: "mt-2 pt-1 border-top" }, el("div", { class: "small fw-semibold mt-1" }, "Im Gerät"), ...buttons.filter(Boolean));
}
function wpFromDevice() {
  live.wpImport = true;
  link.send("wpl");
  renderSide();
}
async function wpDeleteDevice() {
  if (!confirm("Alle Wegpunkte IM GERÄT löschen? Hier im Browser bleiben sie erhalten.")) return;
  live.uploading = true;
  renderSide();
  if (versionAtLeast(live.version, "0.7.15")) link.send("wpx");
  else
    for (let i = (live.dev?.length ?? 0) - 1; i >= 0; i--) {
      link.send("wpd|" + i);
      await new Promise((r) => setTimeout(r, 300));
    }
  live.uploading = false;
  live.dev = null;
  link.send("wpl");
  msg("Wegpunkte im Gerät gelöscht.");
  renderSide();
}
function routesFromDevice() {
  routeBuf = [];
  link.send("rtl");
}
function routesDeleteDevice() {
  if (!confirm("Alle Routen IM GERÄT löschen? Hier im Browser bleiben sie erhalten.")) return;
  link.send(multiRoutes() ? "rtd|" : "rtd");
}
function mapDeleteDevice() {
  if (!confirm("Die Offline-Karte IM GERÄT löschen?")) return;
  link.send("mapx");
  msg("Offline-Karte im Gerät gelöscht.");
}

// Alles vom Gerät holen: Wegpunkte, Routen (ab 0.7.7), Track
function downloadAll() {
  const rt = versionAtLeast(live.version, "0.7.7");
  startBulk(["wp", "tr", ...(rt ? ["rt"] : [])]);
  live.wpImport = true;
  link.send("wpl");
  if (rt) {
    routeBuf = [];
    link.send("rtl");
  }
  trackBuf = "";
  trackTry = 0;
  trackCmd = "trk";
  trackCur = null;
  trackQueue = null;
  link.send("trk");
  armTrackTimeout();
  requestTrackList();
  renderSide();
}
// Alles aufs Gerät: Wegpunkte, dann Routen
async function uploadAll() {
  const rt = versionAtLeast(live.version, "0.7.7");
  startBulk(["wp", ...(rt ? ["rt"] : [])]);
  await upload();
  if (rt) routeUpload();
}
// Alles im Gerät löschen: Wegpunkte (wpx ab 0.7.15, sonst einzeln), Routen, Track
async function deleteAll() {
  if (!confirm("Alle Wegpunkte, Routen und den Track IM GERÄT löschen? Das lässt sich nicht rückgängig machen. Hier im Browser bleibt alles erhalten.")) return;
  const rt = versionAtLeast(live.version, "0.7.7");
  startBulk(["trc", ...(rt ? ["rtd"] : [])]);
  live.uploading = true;
  renderSide();
  if (versionAtLeast(live.version, "0.7.15")) link.send("wpx");
  else
    for (let i = (live.dev?.length ?? 0) - 1; i >= 0; i--) {
      link.send("wpd|" + i);
      await new Promise((r) => setTimeout(r, 300));
    }
  if (rt) link.send(multiRoutes() ? "rtd|" : "rtd");
  link.send("trc");
  live.uploading = false;
  live.dev = null;
  link.send("wpl");
  renderSide();
}

function deviceBar_() {
  const connected = link.connected;
  const busy = live.uploading || routeBusy || trackBuf !== null || !!bulk;
  const onDev = live.dev ? `Auf dem Gerät: ${live.dev.length} von ${MAX_DEVICE} Wegpunkten.` : "Wegpunkte werden gelesen …";
  return deviceBar({
    connected,
    busy: !!link.device && !connected,
    status: live.status,
    version: live.version,
    kinds: ["serial", "ble"],
    connect: async (kind) => {
      try {
        await link.connect(kind);
      } catch (e) {
        msg("Verbindung fehlgeschlagen: " + (e.message ?? e), true);
      }
    },
    disconnect: () => link.disconnect(),
    onError: (t) => msg(t, true),
    hint: "Optional: Gerät per USB oder Bluetooth verbinden, um Wegpunkte, Routen, Tracks und die Offline-Karte auszutauschen.",
    panel: live.old ? [oldBox()] : [
      barButton(trackBuf !== null || live.wpImport ? "Wird gelesen …" : "Alles vom Gerät holen", "fa-download", "outline-primary", downloadAll, busy, "Wegpunkte, Routen und Track vom Gerät holen"),
      barButton(live.uploading || routeBusy ? "Lädt …" : "Alles ins Gerät laden", "fa-upload", "primary", uploadAll, busy || (!wps.length && !routes.some((r) => r.pts.length)), "Wegpunkte und Routen aufs Gerät laden"),
      barButton("Alles im Gerät löschen", "fa-trash", "outline-danger", deleteAll, busy, "Wegpunkte, Routen und Track im Gerät löschen"),
      el("div", { class: "form-text w-100 mt-1" }, onDev + " Schon vorhandene Wegpunkte werden nicht doppelt angelegt."),
    ],
    panelOpen,
    onPanel: (v) => {
      panelOpen = v;
      renderSide();
    },
  });
}

function wpRow(w) {
  const name = el("input", { type: "text", class: "form-control form-control-sm", value: w.name, maxlength: String(NAME_MAX), "aria-label": "Name des Wegpunkts" });
  name.addEventListener("input", () => {
    w.name = cleanName(name.value);
    save();
  });
  name.addEventListener("change", () => drawMarkers());
  return el(
    "li",
    { class: "list-group-item px-2 py-1" + (w.id === selected ? " active" : ""), "data-wp": w.id },
    el(
      "div",
      { class: "d-flex gap-1 align-items-center" },
      name,
      el("button", { type: "button", class: "btn btn-sm btn-light", title: "Auf der Karte zeigen", "aria-label": "Auf der Karte zeigen", onclick: () => select(w.id, true) }, el("i", { class: "fas fa-crosshairs" })),
      el(
        "button",
        {
          type: "button",
          class: "btn btn-sm btn-light",
          title: "Löschen",
          "aria-label": "Löschen",
          onclick: () => {
            wps = wps.filter((x) => x !== w);
            save();
            drawMarkers();
            renderSide();
          },
        },
        el("i", { class: "fas fa-trash" }),
      ),
    ),
    el("div", { class: "small " + (w.id === selected ? "" : "text-muted") }, `${w.lat.toFixed(5)}, ${w.lon.toFixed(5)}`),
  );
}

function renderSide() {
  const side = root.querySelector(".tk-side");
  if (!side) return;
  const keep = side.querySelector(".list-group")?.scrollTop ?? 0;
  root.querySelector(".tk-devbar-slot")?.replaceChildren(deviceBar_());
  side.replaceChildren(
    card(
      "wps",
      "fa-map-marker-alt",
      "Wegpunkte",
      el("span", { class: "badge text-bg-primary" }, String(wps.length)),
      el("div", { class: "form-text mt-0" }, "Diese Wegpunkte sind in diesem Browser gespeichert, getrennt vom Gerät. Löschen oder Zurücksetzen des Geräts ändert sie nicht."),
      el(
        "div",
        {},
        button("Als Datei speichern (GPX)", "fa-save", "outline-primary", saveGpx, !wps.length),
      button("Datei laden (GPX)", "fa-folder-open", "outline-secondary", loadGpx),
      button(wpHidden ? "Alle zeigen" : "Alle verstecken", wpHidden ? "fa-eye" : "fa-eye-slash", "outline-secondary", () => {
        wpHidden = !wpHidden;
        drawMarkers();
        if (!wpHidden) fitAll();
        renderSide();
      }, !wps.length),
      wps.length
        ? button("Im Browser löschen", "fa-trash", "outline-danger", () => {
            if (!confirm("Alle Wegpunkte hier im Browser entfernen? Das Gerät bleibt unverändert.")) return;
            wps = [];
            save();
            drawMarkers();
            renderSide();
          })
        : null,
      ),
      wps.length
        ? el("ul", { class: "list-group mt-2", style: "max-height:50vh;overflow:auto" }, ...wps.map(wpRow))
        : el("div", { class: "form-text" }, "Noch keine Wegpunkte. Auf die Karte klicken, um einen zu setzen. Punkte lassen sich mit der Maus verschieben."),
      devRow(
        button(live.wpImport ? "Wird gelesen …" : "Vom Gerät holen", "fa-download", "outline-primary", wpFromDevice, busyNow()),
        button(live.uploading ? "Lädt …" : "Ins Gerät laden", "fa-upload", "primary", () => upload(), busyNow() || !wps.length),
        button("Im Gerät löschen", "fa-trash", "outline-danger", wpDeleteDevice, busyNow()),
        live.dev ? el("div", { class: "form-text" }, `Im Gerät: ${live.dev.length} von ${MAX_DEVICE} Wegpunkten. Schon vorhandene werden nicht doppelt angelegt.`) : null,
      ),
    ),
    routeBox(),
    trackBox(),
    offlineBox(),
  );
  const lg = side.querySelector(".list-group");
  if (lg) lg.scrollTop = keep;
  updateAim();
}

// Klick auf die Karte bzw. „Punkt hier setzen“ (Fadenkreuz): Kartengebiet, Routenpunkt oder Wegpunkt
function mapAction(ll) {
  if (areaClick(ll)) return;
  if (routeClick(ll)) return;
  const w = { id: newId(), name: nextName(), lat: +ll.lat.toFixed(7), lon: +ll.lng.toFixed(7) };
  wps.push(w);
  save();
  select(w.id);
}
// Fadenkreuz in der Kartenmitte (für Touch und genaues Setzen), sichtbar beim Planen und beim Gebiet wählen
function aimText() {
  if (off.area?.pick) return off.corners.length ? "Ecke 2 hier setzen" : "Ecke 1 hier setzen";
  if (routePlan) return "Routenpunkt hier setzen";
  return null;
}
// Andere Knoten mit Position (kommen vom verbundenen Gerät)
let nodeLayer = null;
link.onNodes = () => {
  clearTimeout(drawNodes.t);
  drawNodes.t = setTimeout(drawNodes, 300);
};
function drawNodes() {
  if (!map) return;
  nodeLayer ??= L.layerGroup().addTo(map);
  nodeLayer.clearLayers();
  if (!link.connected || !link.nodes) return;
  const esc = (t) => String(t).replace(/[<>&"]/g, "");
  for (const n of link.nodes.values()) {
    const p = n.position;
    if (n.num === link.myNode || !p?.latitudeI) continue;
    const name = n.user?.longName || n.user?.shortName || "!" + (n.num >>> 0).toString(16);
    const ago = n.lastHeard ? Math.round(Date.now() / 1000 - n.lastHeard) : null;
    const when = ago === null ? "" : ago < 90 ? "gerade eben" : ago < 5400 ? `vor ${Math.round(ago / 60)} min` : `vor ${Math.round(ago / 3600)} h`;
    L.circleMarker([p.latitudeI * 1e-7, p.longitudeI * 1e-7], { radius: 7, color: "#fff", weight: 2, fillColor: "#198754", fillOpacity: 0.9 })
      .bindTooltip(`<b>${esc(name)}</b>${when ? "<br>" + when : ""}`, { direction: "top" })
      .addTo(nodeLayer);
  }
}

// Live-Position vom Gerät (Befehl pos → P|lat_i|lon_i|fix|sats|zeit, ab 0.7.15). Nach „Spring zum Standort“
// alle 5 s neu, solange verbunden; der Punkt auf der Karte folgt.
const hasPos = () => link.connected && versionAtLeast(live.version, "0.7.15");
let posMarker = null, posTimer = null, posJump = false;
function onPos(f) {
  const lat = +f[1] * 1e-7, lon = +f[2] * 1e-7;
  if (!lat && !lon) {
    if (posJump) msg("Das Gerät hat noch keine GPS-Position" + (+f[4] ? ` (${f[4]} Satelliten)` : "") + ". Bitte draußen kurz warten.", true);
    posJump = false;
    return;
  }
  const ll = [lat, lon];
  if (!posMarker) posMarker = L.circleMarker(ll, { radius: 9, color: "#fff", weight: 3, fillColor: "#0d6efd", fillOpacity: 1 }).bindTooltip("Gerät (live)").addTo(map);
  else posMarker.setLatLng(ll);
  posMarker.setStyle({ fillColor: f[3] === "1" ? "#0d6efd" : "#6c757d" }); // grau = keine aktuelle Fix
  if (posJump) map.setView(ll, Math.max(map.getZoom(), 16));
  posJump = false;
}
function jumpToPos() {
  if (hasPos()) {
    posJump = true;
    link.send("pos");
    clearInterval(posTimer);
    posTimer = setInterval(() => (link.connected ? link.send("pos") : stopPos()), 5000);
    return;
  }
  const p = track?.pts?.at(-1);
  if (p) map.setView([p[0], p[1]], Math.max(map.getZoom(), 16));
}
function stopPos() {
  clearInterval(posTimer);
  posTimer = null;
  posMarker?.remove();
  posMarker = null;
}

// Knöpfe unter der Karte: Standort (live vom Gerät, sonst letzter Track-Punkt) und reihum zu den Wegpunkten
let jumpIdx = -1;
function updateJump() {
  const bar = root?.querySelector(".tk-jump");
  if (!bar) return;
  const can = hasPos() || track?.pts?.length;
  // replaceChildren schreibt null als Text „null“: leere Einträge vorher entfernen
  const btns = [
    can ? button("Spring zum Standort", "fa-location-arrow", "outline-primary", jumpToPos) : null,
    wps.length
      ? button(jumpIdx >= 0 && wps.length > 1 ? `Spring zu Wegpunkten (${(jumpIdx % wps.length) + 1}/${wps.length})` : "Spring zu Wegpunkten", "fa-map-marker-alt", "outline-primary", () => {
          jumpIdx = (jumpIdx + 1) % wps.length;
          select(wps[jumpIdx].id, true);
        })
      : null,
  ];
  bar.replaceChildren(...btns.filter(Boolean));
}
function updateAim() {
  const box = root?.querySelector(".tk-mapbox");
  if (!box) return;
  const t = aimText();
  box.classList.toggle("tk-aim", !!t);
  const b = box.querySelector(".tk-aim-btn");
  if (b) {
    b.lastChild.textContent = t ?? "";
    b.style.display = t ? "" : "none"; // auch wenn die Seite die Regel oben überschreibt: leer nie zeigen
  }
  updateJump();
}
const MAP_CSS = `
.tk-mapbox{position:relative}
.tk-mapbox .leaflet-container,.tk-mapbox .leaflet-grab{cursor:crosshair}
.tk-mapbox .leaflet-dragging .leaflet-grab{cursor:grabbing}
.tk-mapbox .tk-cross,.tk-mapbox .tk-aim-btn{display:none}
.tk-mapbox.tk-aim .tk-cross{display:block;position:absolute;left:50%;top:50%;width:36px;height:36px;margin:-18px 0 0 -18px;z-index:500;pointer-events:none;
 background:linear-gradient(#dc3545,#dc3545) center/2px 100% no-repeat,linear-gradient(#dc3545,#dc3545) center/100% 2px no-repeat;
 border:2px solid #dc3545;border-radius:50%;box-shadow:0 0 0 2px rgba(255,255,255,.8)}
.tk-mapbox.tk-aim .tk-aim-btn{display:inline-block;position:absolute;left:50%;bottom:14px;transform:translateX(-50%);z-index:500}
.tk-more{position:relative}.tk-more>summary{list-style:none}.tk-more>summary::-webkit-details-marker{display:none}
`;
function mount(r) {
  root = r;
  if (!document.getElementById("tk-leaflet-css")) document.head.append(el("style", { id: "tk-leaflet-css" }, leafletCss + MAP_CSS));
  const q = el("input", { type: "search", class: "form-control form-control-sm", placeholder: "Ort suchen, z. B. Potsdam", "aria-label": "Ort suchen" });
  q.addEventListener("keydown", (e) => e.key === "Enter" && search(q.value));
  const mapDiv = el("div", { class: "border rounded", style: "height:70vh;min-height:380px" });
  root.replaceChildren(
    el("div", { class: "tk-devbar-slot" }),
    el(
      "div",
      { class: "row g-3" },
      el(
        "div",
        { class: "col-lg-8" },
        el("div", { class: "input-group input-group-sm mb-2" }, q, el("button", { type: "button", class: "btn btn-outline-secondary", onclick: () => search(q.value) }, el("i", { class: "fas fa-search me-1" }), "Suchen")),
        el(
          "div",
          { class: "tk-mapbox" },
          mapDiv,
          el("div", { class: "tk-cross", "aria-hidden": "true" }),
          el("button", { type: "button", class: "btn btn-danger btn-sm shadow tk-aim-btn", onclick: () => map && mapAction(map.getCenter()) }, el("i", { class: "fas fa-crosshairs me-1" }), ""),
        ),
        el("div", { class: "tk-jump" }),
        el("div", { class: "form-text" }, "Klick auf die Karte (Fadenkreuz-Zeiger) setzt einen Wegpunkt. Wegpunkte bleiben in diesem Browser gespeichert."),
      ),
      el("div", { class: "col-lg-4 tk-side" }),
    ),
  );
  map = L.map(mapDiv, { zoomControl: true }).setView([51.16, 10.45], 6);
  L.tileLayer("https://tile.openstreetmap.org/{z}/{x}/{y}.png", {
    maxZoom: 19,
    attribution: '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a>',
  }).addTo(map);
  layer = L.layerGroup().addTo(map);
  map.on("click", (e) => mapAction(e.latlng));
  drawMarkers();
  drawRoute();
  if (track && !tracks.hidden) drawTrack(true);
  else if (wps.length) fitAll();
  renderSide();
  if (track && trackIdx) showTrackPoint(trackIdx);
  sharedPoint(root);
  // Track aus dem Konfigurator (anderer Tab) sofort übernehmen
  window.addEventListener("storage", (e) => {
    if (e.key !== TRACK_KEY && e.key !== TRACKS_KEY) return;
    tracks = loadTracks();
    track = activeTrack();
    trackIdx = 0;
    drawTrack(true);
    renderSide();
  });
}

// Geteilter Standort von der Live-Seite: ?wp=breite,länge,name → als Wegpunkt übernehmen, Karte zeigen
function sharedPoint(root) {
  const m = takeSharedPoint();
  if (!m) return;
  const lat = +(+m[1]).toFixed(7), lon = +(+m[2]).toFixed(7);
  if (Math.abs(lat) > 90 || Math.abs(lon) > 180) return;
  let w = wps.find((x) => Math.abs(x.lat - lat) < 1e-6 && Math.abs(x.lon - lon) < 1e-6);
  if (!w) {
    w = { id: newId(), name: cleanName(m[3] || nextName()), lat, lon };
    wps.push(w);
    save();
  }
  select(w.id);
  map.setView([lat, lon], 16);
  report("wp", `Geteilter Standort „${w.name}“ als Wegpunkt übernommen. Gerät verbinden und „Alles hochladen (ins Gerät)“ wählen.`);
  renderSide();
  // Liegt die Karte in einem versteckten Reiter der Seite, diesen Reiter öffnen
  if (!root.offsetParent) {
    const pane = root.closest(".tab-pane");
    const tab = pane?.id && document.querySelector(`[data-bs-target="#${pane.id}"], a[href="#${pane.id}"]`);
    if (tab) tab.click();
    else clickMapTab();
  }
  const show = (n) => {
    if (root.offsetParent) {
      map.invalidateSize();
      map.setView([lat, lon], 16);
      root.scrollIntoView({ block: "start" });
    } else if (n) setTimeout(() => show(n - 1), 300);
  };
  setTimeout(() => show(20), 100);
}

const target = document.getElementById("tk-gat-map");
if (target) mount(target);
