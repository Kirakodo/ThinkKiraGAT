// ThinkKira GAT Konfigurator – alle Einstellungen des GAT562 30S T9 per USB (Web Serial) oder Bluetooth (Web Bluetooth).
// Die Firmware spricht das Meshtastic-Protokoll: Einstellungen kommen und gehen als Meshtastic-Config.
// Kein WLAN-Teil (das Gerät hat kein WLAN). Komplett auf Deutsch. Grundlage: Konfigurator von ThinkKira M5.
// Einbettung: <div id="tk-gat-config"></div> + dieses Modul + CSS.
// SPDX-License-Identifier: GPL-3.0-only
import "./shim.js";
import "./style.css";
import { MeshDevice, Protobuf } from "@meshtastic/core";
import { TransportSerial as TransportWebSerial } from "./serial.js";
import { TransportWebBluetooth } from "@meshtastic/transport-web-bluetooth";
import { create, toJson, fromJson, clone } from "@bufbuild/protobuf";
import { renderMessage, el, group, fehlerText, deFehler } from "./form.js";
import { SECTION_LABELS } from "./labels.js";
import { deviceBar, showMsg } from "./devicebar.js";
import { MapUpload, isTkm } from "./mapupload.js";

const P = Protobuf;
const STATUS_CONFIGURED = 7;
const within = (p, ms = 3000) => Promise.race([Promise.resolve(p), new Promise((r) => setTimeout(r, ms))]);

const state = {
  device: null,
  transport: null,
  status: "getrennt",
  myNodeNum: 0,
  metadata: null,
  config: {},
  moduleConfig: {},
  channels: [],
  nodes: new Map(),
  messages: [],
  unread: 0,
  msgTo: "ch:0",
  page: "kira",
  dirty: false,
  lastFrame: 0,
  kira: null, // Einstellungen der Kira-Oberfläche (Befehlskanal Port 287)
};
const KIRA_PORT = 287;
let root;

// ---------- Verbindung ----------
async function connect(kind) {
  try {
    setStatus("verbinde …");
    const transport = kind === "serial" ? await TransportWebSerial.create(115200) : await TransportWebBluetooth.create();
    const device = new MeshDevice(transport);
    Object.assign(state, { device, transport, transportKind: kind === "serial" ? "USB" : "Bluetooth", mapInfo: undefined, mapAsked: false, config: {}, moduleConfig: {}, channels: [], messages: [], unread: 0, metadata: null, lastFrame: Date.now() });
    state.nodes.clear();

    device.events.onDeviceStatus.subscribe((s) => {
      if (s === STATUS_CONFIGURED) setStatus("verbunden");
      else if (s === 2 && state.device === device && !state.closing) {
        closeConnection(device, transport);
        resetConnection("Verbindung verloren");
      } else if (s === 6) setStatus("lese Einstellungen …");
    });
    device.events.onFromRadio.subscribe(() => (state.lastFrame = Date.now()));
    device.events.onMyNodeInfo.subscribe((i) => (state.myNodeNum = i.myNodeNum));
    device.events.onDeviceMetadataPacket.subscribe((m) => ((state.metadata = m.data), renderSoon()));
    device.events.onConfigPacket.subscribe((c) => {
      if (c.payloadVariant.case) state.config[c.payloadVariant.case] = c.payloadVariant.value;
      renderSoon();
    });
    device.events.onModuleConfigPacket.subscribe((c) => {
      if (c.payloadVariant.case) state.moduleConfig[c.payloadVariant.case] = c.payloadVariant.value;
      renderSoon();
    });
    device.events.onChannelPacket.subscribe((ch) => ((state.channels[ch.index] = ch), renderSoon()));
    device.events.onNodeInfoPacket.subscribe((n) => (state.nodes.set(n.num, n), renderSoon()));
    device.events.onMessagePacket.subscribe((m) => {
      state.messages.push({ from: m.from, to: m.to, channel: m.channel, text: m.data, time: m.rxTime?.getTime?.() || Date.now(), mine: m.from === state.myNodeNum });
      if (state.messages.length > 300) state.messages.shift();
      if (m.from !== state.myNodeNum) state.unread++;
      renderSoon();
    });
    device.events.onPositionPacket.subscribe((p) => {
      const n = state.nodes.get(p.from);
      if (n) n.position = p.data;
      renderSoon();
    });
    device.events.onMeshPacket.subscribe((p) => {
      const v = p.payloadVariant?.case === "decoded" ? p.payloadVariant.value : null;
      if (!v || v.portnum !== KIRA_PORT) return;
      kiraLine(new TextDecoder().decode(v.payload));
    });
    await device.configure();
    setTimeout(() => state.device === device && kiraSend("kget"), 1500);
    // Uhr des Geräts nach dem PC stellen (das GAT hat keine Funkuhr)
    device.setTime?.(Math.floor(Date.now() / 1000))?.catch?.(() => {});
  } catch (e) {
    console.error(e);
    if (state.device) await closeConnection(state.device, state.transport);
    resetConnection("Fehler: " + fehlerText(e));
  }
}
async function closeConnection(device, transport) {
  try {
    device?.complete?.();
  } catch {}
  try {
    await within(device?.transport?.toDevice?.close());
  } catch {}
  try {
    await within(transport?.disconnect());
  } catch {}
}
function resetConnection(status) {
  Object.assign(state, { device: null, transport: null, dirty: false });
  setStatus(status);
}
async function disconnect() {
  if (!state.device) return;
  if (state.dirty && !confirm("Es gibt ungespeicherte Änderungen. Trotzdem trennen?")) return;
  state.closing = true;
  setStatus("trenne …");
  await closeConnection(state.device, state.transport);
  state.closing = false;
  resetConnection("getrennt – das Gerät kann jetzt abgezogen werden");
}
window.addEventListener("beforeunload", (e) => state.device && state.dirty && e.preventDefault());
window.addEventListener("pagehide", () => state.device && closeConnection(state.device, state.transport));

// Nach dem Speichern startet das Gerät oft neu: kommt 6 s nichts mehr, Verbindung sauber trennen
async function watchReboot(dev) {
  const t0 = Date.now();
  while (Date.now() - t0 < 15000) {
    await new Promise((r) => setTimeout(r, 2000));
    if (state.device !== dev) return;
    if (Date.now() - state.lastFrame > 6000) {
      await closeConnection(dev, state.transport);
      resetConnection("Gerät startet neu. Verbindung getrennt. Bitte danach neu verbinden.");
      return;
    }
  }
}

function setStatus(s) {
  state.status = s;
  render();
}
let renderTimer;
function renderSoon() {
  // nicht neu zeichnen, während jemand tippt (sonst gehen Eingaben verloren)
  clearTimeout(renderTimer);
  renderTimer = setTimeout(() => {
    const a = document.activeElement;
    if (root?.contains(a) && /INPUT|TEXTAREA|SELECT/.test(a.tagName) && state.page !== "messages") return renderSoon();
    render();
  }, 200);
}
const toast = (t, bad = false) => showMsg(t, bad);

// ---------- Kira-Oberfläche (Port 287) ----------
let kiraBuf = {};
function kiraLine(t) {
  mapper.onText(t);
  if (/^k\|(ready|a\|)/.test(t) || /^k\|ok\|\d+$/.test(t)) return; // Kartenübertragung
  if (t.startsWith("k|info|") || t.startsWith("k|none")) {
    const f = t.split("|");
    state.mapInfo = f[1] === "info" ? { size: +f[2], level: +f[3], bbox: [f[4] * 1e-7, f[5] * 1e-7, f[6] * 1e-7, f[7] * 1e-7], storage: +f[8] } : { none: true, storage: +f[2] };
    renderSoon();
    return;
  }
  if (t.startsWith("k|end|")) {
    state.kira = { ...kiraBuf, version: t.slice(6) };
    kiraBuf = {};
    renderSoon();
  } else if (t.startsWith("k|ok|")) {
    toast("Gespeichert: " + (KIRA_NAMES[t.slice(5)] ?? t.slice(5)));
  } else if (t.startsWith("k|")) {
    const i = t.indexOf("=");
    if (i > 2) kiraBuf[t.slice(2, i)] = t.slice(i + 1);
  } else if (t.startsWith("err|")) toast("Gerät: " + t.slice(4), true);
}
function kiraSend(text) {
  return state.device?.sendPacket(new TextEncoder().encode(text), KIRA_PORT, "self", 0, false, false).catch((e) => console.warn(e));
}
// ---------- Offline-Karte (wie ThinkKiraM5; Karten kommen vom Kartenverzeichnis von ThinkKiraM5) ----------
const mapper = new MapUpload(() => state.device, () => state.myNodeNum);
const mapsUrl = () => root?.dataset.maps || "/_scripts/php/keylink/thinkkira/firmware.php";
const FALLBACK_MAPS = [{ name: "potsdam-ludwigsfelde", title: "Potsdam – Ludwigsfelde", kind: "region", bbox: [52.26, 12.95, 52.45, 13.32] }];
function loadMapList() {
  if (state.mapList !== undefined) return;
  state.mapList = null;
  fetch(mapsUrl() + "?maps=1")
    .then((r) => (r.ok ? r.json() : Promise.reject()))
    .then((j) => {
      state.mapList = Array.isArray(j.maps) && j.maps.length ? j.maps : null;
      renderSoon();
    })
    .catch(() => {});
}
function mapForPosition(list) {
  const p = state.nodes.get(state.myNodeNum)?.position;
  if (!p?.latitudeI) return null;
  const lat = p.latitudeI * 1e-7,
    lon = p.longitudeI * 1e-7;
  const hits = list.filter((m) => lat >= m.bbox[0] && lat <= m.bbox[2] && lon >= m.bbox[1] && lon <= m.bbox[3]);
  const rank = (m) => ({ full: 0, region: 1 })[m.kind] ?? 2;
  hits.sort((a, b) => rank(a) - rank(b) || (a.bbox[2] - a.bbox[0]) * (a.bbox[3] - a.bbox[1]) - (b.bbox[2] - b.bbox[0]) * (b.bbox[3] - b.bbox[1]));
  return hits[0] ?? null;
}
// Kartenauswahl in drei Schritten: Bundesland → Art → Karte (kurze Namen, Details darunter statt in der Liste)
const MAP_KINDS = [
  ["region", "Stadt/Gebiet"],
  ["full", "Alle Wege"],
  ["grid", "Übersicht"],
];
const kindKey = (m) => (m.kind === "full" || m.kind === "region" ? m.kind : "grid");
const MAP_DETAIL = ["", "nur Hauptstraßen", "Straßen und Feldwege", "alle Wege"];
function shortTitle(m) {
  let t = m.title;
  if (m.kind === "full" && m.group && t.startsWith(m.group + " – ")) t = t.slice(m.group.length + 3);
  return t.replace(/^Umgebung /, "");
}
function mapPicker() {
  loadMapList();
  const room = state.mapInfo?.storage ? state.mapInfo.storage - 4096 : 1020 * 1024;
  const list = (state.mapList || FALLBACK_MAPS).filter((m) => !m.bytes || m.bytes <= room);
  if (!list.length) return el("div", { class: "small text-muted mb-2" }, "Keine passende Karte im Verzeichnis.");
  const here = mapForPosition(list);
  if (!state.mapPick || !list.some((m) => m.name === state.mapPick)) state.mapPick = (here ?? list[0]).name;
  const cur = list.find((m) => m.name === state.mapPick);
  const landOf = (m) => m.land ?? "Weitere";
  const lands = [...new Set(list.map(landOf))].sort((x, y) => (x === "Weitere") - (y === "Weitere") || x.localeCompare(y, "de"));
  const land = state.mapLand && lands.includes(state.mapLand) ? state.mapLand : landOf(cur);
  const inLand = list.filter((m) => landOf(m) === land);
  const kinds = MAP_KINDS.filter(([k]) => inLand.some((m) => kindKey(m) === k));
  const kind = state.mapKind && kinds.some(([k]) => k === state.mapKind) ? state.mapKind : kindKey(cur.land === land || landOf(cur) === land ? cur : inLand[0]);
  const maps = inLand.filter((m) => kindKey(m) === kind).sort((x, y) => (x.group ?? "").localeCompare(y.group ?? "", "de") || shortTitle(x).localeCompare(shortTitle(y), "de"));
  const pick = maps.some((m) => m.name === state.mapPick) ? state.mapPick : maps[0]?.name;
  state.mapPick = pick;
  const sel = (label, opts, value, onchange) => {
    const s = el("select", { class: "form-select form-select-sm", "aria-label": label, onchange });
    for (const o of opts) s.append(o);
    s.value = value;
    return el("div", { class: "mb-2" }, el("label", { class: "form-label small mb-0" }, label), s);
  };
  const landSel = sel("Bundesland", lands.map((l) => el("option", { value: l }, l)), land, (e) => ((state.mapLand = e.target.value), (state.mapKind = null), (state.mapPick = null), render()));
  const kindBtns = el(
    "div",
    { class: "btn-group btn-group-sm mb-2", role: "group", "aria-label": "Art der Karte" },
    ...kinds.map(([k, t]) => el("button", { type: "button", class: "btn " + (k === kind ? "btn-primary" : "btn-outline-primary"), onclick: () => ((state.mapKind = k), (state.mapPick = null), render()) }, t)),
  );
  // „Alle Wege“: Teile je Gebiet als Gruppe
  const opts = [];
  let og = null,
    lastGroup;
  for (const m of maps) {
    const o = el("option", { value: m.name }, (here && m.name === here.name ? "📍 " : "") + shortTitle(m));
    if (kind === "full" && m.group) {
      if (m.group !== lastGroup) opts.push((og = el("optgroup", { label: m.group })));
      lastGroup = m.group;
      og.append(o);
    } else opts.push(o);
  }
  const mapSel = sel("Karte", opts, pick, (e) => ((state.mapPick = e.target.value), render()));
  const m = maps.find((x) => x.name === pick);
  const details = m
    ? el("div", { class: "small text-muted mb-2" }, [m.bytes ? Math.round(m.bytes / 1024) + " KB" : null, MAP_DETAIL[m.level] || null, m.title].filter(Boolean).join(" · "))
    : null;
  const toHere =
    here && here.name !== pick
      ? el("button", { type: "button", class: "btn btn-link btn-sm p-0 mb-2", onclick: () => ((state.mapLand = landOf(here)), (state.mapKind = kindKey(here)), (state.mapPick = here.name), render()) }, "📍 Karte für meinen Standort: " + shortTitle(here))
      : null;
  return el("div", {}, toHere, landSel, kindBtns, mapSel, details);
}
async function pickFile(accept) {
  return new Promise((res) => {
    const i = el("input", { type: "file", accept, onchange: () => res(i.files[0] ?? null) });
    i.click();
  });
}
async function uploadMap(bytes, label) {
  if (!state.device) return toast("Bitte zuerst das Gerät verbinden.", true);
  if (state.status !== "verbunden") return toast("Das Gerät verbindet sich noch. Bitte warten, bis oben „verbunden“ steht.", true);
  if (!isTkm(bytes)) return toast("Das ist keine ThinkKira-Kartendatei (.tkm).", true);
  if (state.mapInfo?.storage === 0) return toast("Im Gerät wurde kein Kartenspeicher gefunden.", true);
  state.mapUp = { total: bytes.length, sent: 0, label, cancel: false };
  state.mapLogText = null;
  render();
  try {
    await mapper.upload(bytes, {
      label,
      cancelled: () => state.mapUp?.cancel,
      onProgress: (sent) => {
        state.mapUp.sent = sent;
        render();
      },
    });
    kiraSend("mapi");
    toast("Karte „" + label + "“ übertragen (" + Math.round(bytes.length / 1024) + " KB).");
  } catch (e) {
    mapper.mlog("Fehler:", e.message);
    state.mapLogText = mapper.log.join("\n");
    toast("Karte: " + fehlerText(e), true);
  } finally {
    state.mapUp = null;
    render();
  }
}
function mapBox() {
  if (state.device && state.mapInfo === undefined && !state.mapAsked) {
    state.mapAsked = true;
    setTimeout(() => kiraSend("mapi"), 0);
  }
  const mi = state.mapInfo,
    up = state.mapUp;
  const info = !mi
    ? el("div", { class: "small text-muted mb-2" }, "Frage das Gerät … (ab Firmware 0.7.0)")
    : mi.storage === 0
      ? el("div", { class: "small text-danger mb-2" }, "Im Gerät wurde kein Kartenspeicher gefunden.")
      : mi.none
        ? el("div", { class: "small text-muted mb-2" }, `Keine Karte im Gerät (Platz: ${Math.round((mi.storage - 4096) / 1024)} KB).`)
        : el("div", { class: "small mb-2" }, `Im Gerät: ${Math.round(mi.size / 1024)} KB, Detailstufe ${mi.level}, ${mi.bbox[0].toFixed(2)}–${mi.bbox[2].toFixed(2)} N, ${mi.bbox[1].toFixed(2)}–${mi.bbox[3].toFixed(2)} O`);
  return group(
    "Offline-Karte",
    info,
    up
      ? el(
          "div",
          {},
          el("div", { class: "small mb-1" }, `Übertrage „${up.label}“ … ${Math.round(up.sent / 1024)} von ${Math.round(up.total / 1024)} KB`),
          el("div", { class: "progress mb-2", role: "progressbar", "aria-label": "Fortschritt" }, el("div", { class: "progress-bar", style: `width:${Math.round((100 * up.sent) / up.total)}%` })),
          btn("Abbrechen", () => (up.cancel = true), "outline-danger", "fa-times"),
        )
      : el(
          "div",
          {},
          mapPicker(),
          btn(
            "Karte laden",
            async () => {
              const m = (state.mapList || FALLBACK_MAPS).find((x) => x.name === state.mapPick) ?? FALLBACK_MAPS[0];
              try {
                toast("Lade Karte „" + m.title + "“ …");
                const r = await fetch(mapsUrl() + "?map=" + encodeURIComponent(m.name));
                if (!r.ok) throw deFehler("Karte nicht erreichbar (" + r.status + ").");
                await uploadMap(new Uint8Array(await r.arrayBuffer()), m.title);
              } catch (e) {
                toast(fehlerText(e), true);
              }
            },
            "primary",
            "fa-map",
          ),
          btn(
            "Kartendatei wählen …",
            async () => {
              const f = await pickFile(".tkm");
              if (f) await uploadMap(new Uint8Array(await f.arrayBuffer()), f.name);
            },
            "outline-secondary",
            "fa-folder-open",
          ),
          mi && !mi.none ? btn("Karte löschen", () => confirm("Die Offline-Karte im Gerät löschen?") && kiraSend("mapx"), "outline-danger", "fa-trash") : null,
          state.mapLogText ? btn("Fehlerprotokoll kopieren", () => navigator.clipboard.writeText(state.mapLogText).then(() => toast("Protokoll kopiert.")), "outline-secondary", "fa-clipboard") : null,
        ),
    hint("Gleiche Karten wie bei ThinkKiraM5. Übertragung per USB dauert einige Minuten, per Bluetooth länger. Kartendaten © OpenStreetMap-Mitwirkende (ODbL)."),
  );
}

const KIRA_NAMES = { radio: "Funk", lang: "Sprache", lightoff: "Anzeige aus", beep: "Töne", replies: "Schnellantworten", soskey: "SOS-Taste", sostext: "SOS-Text", leds: "LED-Hinweise", profile: "Energie", alarm: "Wecker", mapfollow: "Karte folgt" };

// ---------- Speichern ----------
async function withEdit(fn) {
  const d = state.device;
  if (!d) return toast("Bitte zuerst das Gerät verbinden.", true);
  const b = document.activeElement?.tagName === "BUTTON" ? document.activeElement : null;
  const label = b?.innerHTML;
  if (b) {
    b.disabled = true;
    b.replaceChildren(el("span", { class: "spinner-border spinner-border-sm me-1", "aria-hidden": "true" }), "Speichere …");
  }
  try {
    // nicht auf Bestätigungen warten (kommen nicht immer): fertig, wenn alles zum Gerät geschrieben ist
    const quiet = (pr) => pr?.catch?.((e) => console.warn("Speichern:", e));
    quiet(d.beginEditSettings?.());
    quiet(fn(d));
    quiet(d.commitEditSettings());
    const t0 = Date.now();
    while (d.queue?.queue?.some((q) => !q.sent)) {
      if (Date.now() - t0 > 15000) throw deFehler("Das Gerät nimmt keine Daten an.");
      await new Promise((r) => setTimeout(r, 100));
    }
    toast("Gespeichert. Das Gerät übernimmt die Einstellungen (startet ggf. neu).");
    state.dirty = false;
    watchReboot(d);
    if (b) b.replaceChildren(icon("fa-check"), "Gespeichert");
  } catch (e) {
    console.error(e);
    toast("Fehler beim Speichern: " + fehlerText(e), true);
    if (b) b.replaceChildren(icon("fa-exclamation-triangle"), "Fehler");
  } finally {
    if (b)
      setTimeout(() => {
        b.disabled = false;
        b.innerHTML = label;
      }, 3000);
  }
}
const saveConfig = (section) => withEdit((d) => d.setConfig(create(P.Config.ConfigSchema, { payloadVariant: { case: section, value: state.config[section] } })));
const saveModule = (section) => withEdit((d) => d.setModuleConfig(create(P.ModuleConfig.ModuleConfigSchema, { payloadVariant: { case: section, value: state.moduleConfig[section] } })));

// ---------- Sicherung ----------
function backupObject() {
  const out = { thinkkira: 1, device: "gat562", created: new Date().toISOString(), config: {}, moduleConfig: {}, channels: [], owner: null };
  for (const [k, v] of Object.entries(state.config)) out.config[k] = toJson(P.Config.ConfigSchema, create(P.Config.ConfigSchema, { payloadVariant: { case: k, value: v } }));
  for (const [k, v] of Object.entries(state.moduleConfig))
    out.moduleConfig[k] = toJson(P.ModuleConfig.ModuleConfigSchema, create(P.ModuleConfig.ModuleConfigSchema, { payloadVariant: { case: k, value: v } }));
  for (const ch of state.channels) if (ch) out.channels.push(toJson(P.Channel.ChannelSchema, ch));
  const me = state.nodes.get(state.myNodeNum);
  if (me?.user) out.owner = toJson(P.Mesh.UserSchema, me.user);
  return out;
}
function downloadBackup() {
  const blob = new Blob([JSON.stringify(backupObject(), null, 2)], { type: "application/json" });
  el("a", { href: URL.createObjectURL(blob), download: `thinkkira-gat-backup-${new Date().toISOString().slice(0, 10)}.json` }).click();
}
async function restoreBackup(file) {
  let data;
  try {
    data = JSON.parse(await file.text());
  } catch {
    return toast("Keine gültige Sicherung", true);
  }
  if (!data.config) return toast("Keine gültige Sicherung", true);
  await withEdit((d) => {
    const all = [];
    for (const j of Object.values(data.config)) all.push(d.setConfig(fromJson(P.Config.ConfigSchema, j)));
    for (const j of Object.values(data.moduleConfig ?? {})) all.push(d.setModuleConfig(fromJson(P.ModuleConfig.ModuleConfigSchema, j)));
    for (const j of data.channels ?? []) all.push(d.setChannel(fromJson(P.Channel.ChannelSchema, j)));
    if (data.owner) all.push(d.setOwner(fromJson(P.Mesh.UserSchema, data.owner)));
    return Promise.all(all);
  });
}

// ---------- Bausteine ----------
const icon = (name) => el("i", { class: "fas " + name + " me-1" });
const btn = (text, onclick, kind = "primary", ic) => el("button", { type: "button", class: "btn btn-sm btn-" + kind + " me-2 mt-2", onclick }, ic ? icon(ic) : null, text);
const grid = (...cols) => el("div", { class: "row g-3 mb-3" }, ...cols.filter(Boolean).map((c) => el("div", { class: "col-lg-6" }, c)));
const hint = (t) => el("div", { class: "form-text mb-2" }, t);
const hex = (n) => "!" + (n >>> 0).toString(16).padStart(8, "0");

// Was es beim GAT562 nicht gibt oder fest ist: ausblenden
const HIDE = {
  device: ["buttonGpio", "buzzerGpio"],
  position: ["rxGpio", "txGpio", "gpsEnGpio"],
  power: ["adcMultiplierOverride", "deviceBatteryInaAddress", "powermonEnables"],
  display: ["oled", "compassOrientation", "wakeOnTapOrMotion"],
  lora: ["paFanDisabled"],
};
// nicht in der Firmware enthalten oder ohne Hardware (kein Mikrofon, kein RGB-Licht, kein WLAN)
const HIDE_MODULES = ["audio", "paxcounter", "remoteHardware", "storeForward", "tak", "ambientLighting", "dropzone"];
const HINTS = {
  lora: "Für Deutschland: Region EU_868. Sendeleistung höchstens 22 dBm am Chip, die Endstufe macht daraus bis 30 dBm (1 W). Nie ohne Antenne senden.",
  position: "GPS: Quectel L76K im Gerät. Feste Position nur, wenn GPS aus ist.",
  power: "Akku 2500 mAh. Stromsparen verlängert die Laufzeit, Bluetooth geht dann nach einer Weile aus.",
  display: "Einstellungen für das 1,3\"-OLED. Wie es aussieht, zeigt der Designer.",
  bluetooth: "Bluetooth braucht das Handy (Meshtastic-App) und dieser Konfigurator ohne Kabel. PIN-Modus „fester PIN“ = immer gleicher PIN.",
  security: "Admin-Schlüssel nur ändern, wenn du weißt, wofür. Falsche Werte sperren die Fernverwaltung.",
  device: "Rolle „Client“ ist für ein Handfunkgerät richtig.",
};

const PAGES = [
  { id: "kira", title: "ThinkKira", ic: "fa-sliders-h" },
  { id: "device", title: "Gerät", ic: "fa-microchip" },
  { id: "messages", title: "Nachrichten", ic: "fa-envelope" },
  { id: "nodes", title: "Knoten", ic: "fa-users" },
  { id: "channels", title: "Kanäle", ic: "fa-comments" },
  { id: "cfg:lora", title: "Funk", ic: "fa-broadcast-tower" },
  { id: "cfg:position", title: "GPS", ic: "fa-map-marker-alt" },
  { id: "cfg:power", title: "Energie", ic: "fa-battery-three-quarters" },
  { id: "cfg:bluetooth", title: "Bluetooth", ic: "fa-mobile-alt" },
  { id: "cfg:display", title: "Anzeige", ic: "fa-tv" },
  { id: "cfg:security", title: "Sicherheit", ic: "fa-lock" },
  { id: "modules", title: "Module", ic: "fa-puzzle-piece" },
  { id: "system", title: "System", ic: "fa-cog" },
];

function infoRow() {
  const md = state.metadata;
  const me = state.nodes.get(state.myNodeNum);
  const item = (label, value) => el("div", { class: "col-6 col-md-3" }, el("div", { class: "small text-muted" }, label), el("div", { class: "fw-bold" }, value));
  const bat = me?.deviceMetrics?.batteryLevel;
  return el(
    "div",
    { class: "row g-2 mb-3" },
    item("Name", me?.user?.longName ?? "–"),
    item("Knoten-Nr.", state.myNodeNum ? hex(state.myNodeNum) : "–"),
    item("Firmware", md?.firmwareVersion ?? "–"),
    item("Akku", bat ? (bat > 100 ? "lädt (USB)" : bat + " %") : "–"),
  );
}

function pageDevice() {
  const me = state.nodes.get(state.myNodeNum);
  let nameBox = null;
  if (me?.user) {
    const user = clone(P.Mesh.UserSchema, me.user);
    nameBox = group(
      "Name",
      hint("Langer Name bis 39 Zeichen, Kurzname 4 Zeichen (erscheint im Funknetz und auf dem Display)."),
      renderMessage(P.Mesh.UserSchema, user, { skip: ["id", "macaddr", "hwModel", "publicKey", "role", "isUnmessagable"] }),
      btn("Name speichern", () => withEdit((d) => d.setOwner(user)), "primary", "fa-save"),
    );
  }
  return el("div", {}, grid(nameBox, configBox("device")));
}

function configBox(section) {
  const msg = state.config[section];
  if (!msg) return group(SECTION_LABELS[section] ?? section, el("div", { class: "text-muted small" }, "Noch nicht vom Gerät geladen."));
  const schema = P.Config.ConfigSchema.fields.find((f) => f.localName === section).message;
  const box = group(
    SECTION_LABELS[section] ?? section,
    HINTS[section] ? hint(HINTS[section]) : null,
    renderMessage(schema, msg, { skip: HIDE[section] ?? [] }),
    btn("Speichern", () => saveConfig(section), "primary", "fa-save"),
  );
  box.addEventListener("change", () => (state.dirty = true));
  return box;
}

function pageChannels() {
  const boxes = [];
  for (let i = 0; i < 8; i++) {
    const ch = state.channels[i];
    if (!ch) continue;
    boxes.push(group(`Kanal ${i}${i === 0 ? " (primär)" : ""}`, renderMessage(P.Channel.ChannelSchema, ch, { skip: ["index"] }), btn(`Kanal ${i} speichern`, () => withEdit((d) => d.setChannel(ch)), "primary", "fa-save")));
  }
  return el("div", {}, hint("Kanal 0 ist der Hauptkanal. Rolle „Disabled“ schaltet einen Kanal aus. Gleicher Name und Schlüssel = gleicher Kanal wie die anderen."), grid(...boxes));
}

function pageModules() {
  const boxes = [];
  for (const f of P.ModuleConfig.ModuleConfigSchema.fields) {
    const msg = state.moduleConfig[f.localName];
    if (!msg || HIDE_MODULES.includes(f.localName)) continue;
    boxes.push(group(SECTION_LABELS[f.localName] ?? f.localName, renderMessage(f.message, msg), btn("Speichern", () => saveModule(f.localName), "primary", "fa-save")));
  }
  return grid(...boxes);
}

function pageKira() {
  const k = state.kira;
  if (!k)
    return grid(group("ThinkKira", el("div", { class: "text-muted small" }, "Einstellungen werden geladen … (ab Firmware 0.5.0)"), btn("Neu laden", () => kiraSend("kget"), "outline-secondary", "fa-sync")));
  const f = { ...k };
  const sel = (key, opts) => {
    const s = el("select", { class: "form-select form-select-sm", onchange: (e) => (f[key] = e.target.value) });
    for (const [v, t] of opts) s.append(el("option", { value: v, selected: String(f[key]) === String(v) ? "" : null }, t));
    return s;
  };
  const row = (label, input) => el("div", { class: "mb-2" }, el("label", { class: "form-label small mb-0" }, label), input);
  const txt = (key, max) => el("input", { class: "form-control form-control-sm", maxlength: String(max), value: f[key] ?? "", oninput: (e) => (f[key] = e.target.value.replace(/[|\n]/g, "")) });
  const [aOn, aHm, aDays] = (f.alarm ?? "0,700,31").split(",").map(Number);
  const alarmOn = el("input", { type: "checkbox", class: "form-check-input me-1", checked: aOn ? "" : null });
  const alarmTime = el("input", { type: "time", class: "form-control form-control-sm", value: String(Math.floor(aHm / 100)).padStart(2, "0") + ":" + String(aHm % 100).padStart(2, "0") });
  const alarmDays = sel("_days", [[31, "Mo–Fr"], [127, "täglich"], [96, "Sa+So"], [0, "einmalig"]]);
  f._days = [31, 127, 96, 0].includes(aDays) ? aDays : 31;
  alarmDays.value = String(f._days);
  const replies = el("textarea", { rows: "8", class: "form-control form-control-sm" }, (f.replies ?? "").split(";").join("\n"));
  const save = async () => {
    f.replies = replies.value.split("\n").map((x) => x.trim().replace(/[;|]/g, ",")).filter(Boolean).join(";");
    if (f.replies.length > 169) return toast("Schnellantworten: zusammen höchstens 169 Zeichen.", true);
    const [h, m] = alarmTime.value.split(":").map(Number);
    f.alarm = `${alarmOn.checked ? 1 : 0},${(h || 0) * 100 + (m || 0)},${f._days}`;
    const keys = ["lang", "lightoff", "beep", "replies", "soskey", "sostext", "leds", "alarm", "profile", "radio", "mapfollow"].filter((x) => String(f[x]) !== String(k[x]));
    if (!keys.length) return toast("Keine Änderungen.");
    for (const x of keys) {
      await kiraSend(`kset|${x}=${f[x]}`);
      await new Promise((r) => setTimeout(r, 300));
    }
    state.kira = { ...k, ...Object.fromEntries(keys.map((x) => [x, String(f[x])])) };
    if (keys.includes("radio") || keys.includes("profile")) watchReboot(state.device);
  };
  return grid(
    group(
      "Bedienung",
      hint("Einstellungen der ThinkKira-Oberfläche am Gerät (Firmware " + (k.version ?? "?") + ")."),
      row("Funk (Gerät startet neu)", sel("radio", [["kira", "Kira-Funk (wie ThinkKiraM5/ThinkKiraSX)"], ["meshtastic", "Meshtastic"]])),
      row("Sprache", sel("lang", [["de", "Deutsch"], ["en", "English"]])),
      row("Anzeige aus nach", sel("lightoff", [[0, "15 s"], [1, "30 s"], [2, "1 min"], [3, "5 min"], [4, "nie"]])),
      row("Töne", sel("beep", [[1, "an"], [0, "aus"]])),
      row("LED-Hinweise (blau)", sel("leds", [[1, "an"], [0, "aus"]])),
      row("Energie", sel("profile", [[255, "Eigene Einstellungen"], [0, "Wandern (GPS 30 s)"], [1, "Basis (GPS 5 min)"], [2, "Nur Nachrichten (GPS aus)"], [3, "Maximal sparen (GPS und Bluetooth aus)"], [4, "Automatisch (GPS je nach Nutzung und Akku)"]])),
      row("Karte folgt der Position", sel("mapfollow", [[0, "immer"], [1, "erst am Rand"], [2, "nie"]])),
    ),
    group(
      "SOS und Wecker",
      row("SOS-Taste (lang drücken, 5 s Countdown)", sel("soskey", [[1, "# lang"], [2, "* lang"], [3, "0 lang"], [0, "aus"]])),
      row("SOS-Text", txt("sostext", 40)),
      el("div", { class: "form-check mb-1" }, el("label", { class: "form-check-label small" }, alarmOn, "Wecker an")),
      row("Weckzeit", alarmTime),
      row("Tage", alarmDays),
    ),
    group("Schnellantworten", hint("Eine Antwort pro Zeile, zusammen höchstens 169 Zeichen. Am Gerät: Nachrichten → Mitte."), replies,
      btn("Alles speichern", save, "primary", "fa-save"), btn("Neu laden", () => kiraSend("kget"), "outline-secondary", "fa-sync")),
    mapBox(),
  );
}

function pageSystem() {
  const restore = el("input", { type: "file", class: "form-control form-control-sm", accept: "application/json,.json" });
  restore.addEventListener("change", () => restore.files[0] && restoreBackup(restore.files[0]));
  const ask = (q, fn) => () => confirm(q) && fn();
  return grid(
    group(
      "Sicherung",
      hint("Alle Einstellungen, Kanäle und den Namen als Datei sichern oder zurückspielen."),
      btn("Alle Einstellungen sichern", downloadBackup, "primary", "fa-download"),
      el("div", { class: "mt-3" }, el("label", { class: "form-label small mb-1" }, "Sicherung wiederherstellen"), restore),
    ),
    group(
      "Gerät",
      btn("Neustart", () => state.device?.reboot(2), "outline-secondary", "fa-redo"),
      btn("Ausschalten", ask("Gerät ausschalten? Einschalten danach mit der Taste am Gerät.", () => state.device?.shutdown(2)), "outline-secondary", "fa-power-off"),
      btn(
        "Update-Modus (USB-Laufwerk)",
        ask("Gerät in den Update-Modus schalten? Es erscheint als Laufwerk, dann im Loader die Firmware aufspielen.", () => state.device?.enterDfuMode()),
        "outline-primary",
        "fa-microchip",
      ),
      hint("Update-Modus öffnet das USB-Laufwerk ohne Knopf: danach im Tab „Loader“ weitermachen."),
    ),
    group(
      "Zurücksetzen",
      btn("Knotenliste leeren", ask("Alle bekannten Knoten vergessen?", () => state.device?.resetNodes()), "outline-danger", "fa-users-slash"),
      btn("Einstellungen auf Werkszustand", ask("Alle Einstellungen zurücksetzen? Kanäle und Name gehen verloren.", () => state.device?.factoryResetConfig()), "outline-danger", "fa-undo"),
      btn("Komplett auf Werkszustand", ask("Wirklich ALLES löschen (auch Schlüssel und Knoten)?", () => state.device?.factoryResetDevice()), "danger", "fa-exclamation-triangle"),
    ),
  );
}

// ---------- Nachrichten & Knoten ----------
function nodeLabel(num) {
  if (num === state.myNodeNum) return "Ich";
  const u = state.nodes.get(num)?.user;
  return u?.longName || u?.shortName || hex(num);
}
const agoText = (sec) => {
  if (!sec) return "–";
  const d = Date.now() / 1000 - sec;
  return d < 90 ? "gerade eben" : d < 5400 ? `vor ${Math.round(d / 60)} min` : d < 172800 ? `vor ${Math.round(d / 3600)} h` : `vor ${Math.round(d / 86400)} Tagen`;
};
function distKm(a, b) {
  if (!a?.latitudeI || !b?.latitudeI) return null;
  const r = Math.PI / 180,
    la1 = a.latitudeI * 1e-7,
    la2 = b.latitudeI * 1e-7;
  const h = Math.sin(((la2 - la1) * r) / 2) ** 2 + Math.cos(la1 * r) * Math.cos(la2 * r) * Math.sin(((b.longitudeI - a.longitudeI) * 1e-7 * r) / 2) ** 2;
  return 2 * 6371 * Math.asin(Math.sqrt(h));
}
const kmText = (d) => (d === null ? "–" : d < 1 ? Math.round(d * 1000) + " m" : d.toFixed(d < 10 ? 1 : 0).replace(".", ",") + " km");

function pageMessages() {
  state.unread = 0;
  const chans = state.channels.filter((c) => c && c.role !== 0);
  const others = [...state.nodes.values()].filter((n) => n.num !== state.myNodeNum).sort((a, b) => (b.lastHeard ?? 0) - (a.lastHeard ?? 0));
  const sel = el("select", { class: "form-select form-select-sm", "aria-label": "Empfänger", onchange: (e) => ((state.msgTo = e.target.value), render()) });
  sel.append(el("optgroup", { label: "An alle im Kanal" }, ...chans.map((c) => el("option", { value: "ch:" + c.index }, `Kanal ${c.index}: ${c.settings?.name || (c.index === 0 ? "Standard" : "ohne Namen")}`))));
  if (others.length) sel.append(el("optgroup", { label: "Direkt an" }, ...others.map((n) => el("option", { value: "dm:" + n.num }, nodeLabel(n.num)))));
  if (![...sel.querySelectorAll("option")].some((o) => o.value === state.msgTo)) state.msgTo = "ch:0";
  sel.value = state.msgTo;
  const [kind, id] = state.msgTo.split(":");
  const inConv = (m) => (kind === "ch" ? m.to === 0xffffffff && m.channel === +id : (m.from === +id && m.to === state.myNodeNum) || (m.mine && m.to === +id));
  const list = state.messages.filter(inConv);
  const hadFocus = document.activeElement?.classList?.contains("tk-msg-input");
  const txt = el("input", { type: "text", class: "form-control tk-msg-input", maxlength: "200", placeholder: "Nachricht …", "aria-label": "Nachricht", value: state.msgDraft ?? "" });
  txt.addEventListener("input", () => (state.msgDraft = txt.value));
  if (hadFocus) setTimeout(() => txt.focus(), 0);
  const send = async () => {
    const t = txt.value.trim();
    if (!t) return;
    try {
      const ch = kind === "ch" ? +id : 0;
      state.messages.push({ from: state.myNodeNum, to: kind === "ch" ? 0xffffffff : +id, channel: ch, text: t, time: Date.now(), mine: true });
      txt.value = state.msgDraft = "";
      render();
      await state.device.sendText(t, kind === "ch" ? "broadcast" : +id, true, ch);
    } catch (e) {
      toast("Nicht gesendet: " + fehlerText(e), true);
    }
  };
  txt.addEventListener("keydown", (e) => e.key === "Enter" && send());
  const box = el(
    "div",
    { class: "border rounded p-2 mb-2", style: "height:50vh;min-height:240px;overflow:auto" },
    ...(list.length
      ? list.map((m) =>
          el(
            "div",
            { class: "d-flex mb-2 " + (m.mine ? "justify-content-end" : "") },
            el(
              "div",
              { class: "px-2 py-1 rounded " + (m.mine ? "text-bg-primary" : "bg-body-secondary"), style: "max-width:80%" },
              el("div", { class: "small opacity-75" }, (m.mine ? "Ich" : nodeLabel(m.from)) + " · " + new Date(m.time).toLocaleTimeString("de-DE", { hour: "2-digit", minute: "2-digit" })),
              el("div", { style: "white-space:pre-wrap;word-break:break-word" }, m.text),
            ),
          ),
        )
      : [el("div", { class: "text-muted small" }, "Noch keine Nachrichten in diesem Gespräch.")]),
  );
  setTimeout(() => (box.scrollTop = box.scrollHeight), 0);
  return el(
    "div",
    {},
    el("div", { class: "mb-2" }, sel),
    box,
    el("div", { class: "input-group" }, txt, el("button", { type: "button", class: "btn btn-primary", onclick: send }, icon("fa-paper-plane"), "Senden")),
    hint("Hier erscheinen Nachrichten, die ankommen, solange die Seite verbunden ist."),
  );
}

function pageNodes() {
  const me = state.nodes.get(state.myNodeNum);
  const list = [...state.nodes.values()].filter((n) => n.num !== state.myNodeNum).sort((a, b) => (b.lastHeard ?? 0) - (a.lastHeard ?? 0));
  if (!list.length) return el("p", { class: "text-muted" }, "Das Gerät kennt noch keine anderen Knoten.");
  const rows = list.map((n) => {
    const bat = n.deviceMetrics?.batteryLevel;
    return [
      el("div", {}, el("div", { class: "fw-bold" }, nodeLabel(n.num)), el("div", { class: "small text-muted" }, (n.user?.shortName ? n.user.shortName + " · " : "") + hex(n.num))),
      agoText(n.lastHeard),
      bat ? (bat > 100 ? "Netzteil" : bat + " %") : "–",
      kmText(distKm(me?.position, n.position)),
      n.snr ? n.snr.toFixed(1) + " dB" : "–",
      n.hopsAway === undefined ? "–" : n.hopsAway === 0 ? "direkt" : n.hopsAway + " Sprünge",
      el("button", { type: "button", class: "btn btn-sm btn-outline-primary", title: "Nachricht schreiben", onclick: () => ((state.msgTo = "dm:" + n.num), (state.page = "messages"), render()) }, el("i", { class: "fas fa-envelope" })),
    ];
  });
  return el(
    "div",
    { class: "table-responsive" },
    el(
      "table",
      { class: "table table-sm table-striped mb-2" },
      el("thead", {}, el("tr", {}, ...["Knoten", "Zuletzt gehört", "Akku", "Abstand", "Signal", "Weg", ""].map((h) => el("th", {}, h)))),
      el("tbody", {}, ...rows.map((r) => el("tr", {}, ...r.map((c) => el("td", {}, c))))),
    ),
  );
}

function pageContent() {
  const p = state.page;
  if (p === "device") return pageDevice();
  if (p === "messages") return pageMessages();
  if (p === "nodes") return pageNodes();
  if (p === "channels") return pageChannels();
  if (p.startsWith("cfg:")) return grid(configBox(p.slice(4)));
  if (p === "modules") return pageModules();
  if (p === "kira") return pageKira();
  if (p === "system") return pageSystem();
  return null;
}

function render() {
  if (!root) return;
  const connected = !!state.device;
  const ok = state.status === "verbunden";
  const kids = [
    deviceBar({
      connected,
      busy: false,
      kinds: ["serial", "ble"],
      status: ok ? "verbunden per " + state.transportKind : state.status,
      connect: (kind) => connect(kind),
      disconnect,
      onError: (t) => toast(t, true),
    }),
  ];
  if (!("serial" in navigator) && !("bluetooth" in navigator)) kids.push(el("div", { class: "alert alert-warning" }, "Dein Browser kann nicht auf USB oder Bluetooth zugreifen. Bitte Chrome oder Edge am Computer verwenden."));
  if (!connected) {
    kids.push(
      el(
        "ol",
        { class: "text-muted" },
        el("li", {}, "Gerät einschalten und per USB-C an den PC stecken (oder Bluetooth am PC an)."),
        el("li", {}, "Oben „USB“ oder „Bluetooth“ klicken und das Gerät wählen (USB: Anschluss mit „ThinkKira“ oder „nRF“)."),
        el("li", {}, "Warten, bis alle Einstellungen geladen sind. Danach Bereich wählen, ändern, „Speichern“."),
      ),
    );
  } else {
    kids.push(infoRow());
    const go = (id) => ((state.page = id), render());
    const pick = el("select", { class: "form-select mb-3 d-md-none", "aria-label": "Bereich wählen", onchange: (e) => go(e.target.value) });
    for (const pg of PAGES) pick.append(el("option", { value: pg.id, selected: state.page === pg.id ? "" : null }, pg.title + (pg.id === "messages" && state.unread ? ` (${state.unread} neu)` : "")));
    const nav = el("ul", { class: "nav nav-pills flex-wrap gap-1 mb-3 d-none d-md-flex" });
    for (const pg of PAGES)
      nav.append(
        el(
          "li",
          { class: "nav-item" },
          el(
            "button",
            { type: "button", class: "nav-link py-1 px-2" + (state.page === pg.id ? " active" : ""), onclick: () => go(pg.id) },
            icon(pg.ic),
            pg.title,
            pg.id === "messages" && state.unread && state.page !== "messages" ? el("span", { class: "badge text-bg-danger ms-1" }, String(state.unread)) : null,
          ),
        ),
      );
    kids.push(pick, nav, pageContent());
  }
  root.replaceChildren(...kids.filter(Boolean));
}

function start() {
  root = document.getElementById("tk-gat-config");
  if (!root || root.dataset.tkStarted) return;
  root.dataset.tkStarted = "1";
  render();
}
if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start);
else start();
