// ThinkKira GAT Konfigurator – alle Einstellungen des GAT562 30S T9 per USB (Web Serial) oder Bluetooth (Web Bluetooth).
// Die Firmware spricht das Meshtastic-Protokoll: Einstellungen kommen und gehen als Meshtastic-Config.
// Kein WLAN-Teil (das Gerät hat kein WLAN). Komplett auf Deutsch.
// Einbettung: <div id="tk-gat-config"></div> + dieses Modul + CSS.
// SPDX-License-Identifier: GPL-3.0-only
import "./shim.js";
import "./style.css";
import { MeshDevice, Protobuf } from "@meshtastic/core";
import { TransportSerial as TransportWebSerial } from "./serial.js";
import { TransportWebBluetooth } from "@meshtastic/transport-web-bluetooth";
import { create, toJson, fromJson, clone } from "@bufbuild/protobuf";
import { renderMessage, el, group, fehlerText, deFehler, neueFelder, telemetrieAn, mitTelemetrie } from "./form.js";
import { SECTION_LABELS } from "./labels.js";
import { deviceBar, showMsg } from "./devicebar.js";
import { einstellungenZeigen, enumText, werte, feldNamen, funkAbschnitte, dateiWaehlen } from "./einstellungen.js";
import { mqttSeite, mqttWert, mqttAntwort } from "./mqtt.js";
import { fuerAlleKnopf, einstellungen } from "./fueralle.js";
import { kiraBefehl, geschrieben, seitenSchutz } from "./speichern.js";
import { chipNummer, neuerSchluessel, ohneFremdeSchluessel, sicherheitSenden } from "./schluessel.js";
import { festerStandortBox, koordinaten, ortenKnopf } from "./standort.js";

const P = Protobuf;
const STATUS_CONFIGURED = 7;
const within = (p, ms = 3000) => Promise.race([Promise.resolve(p), new Promise((r) => setTimeout(r, ms))]);

const state = {
  device: null,
  transport: null,
  status: "getrennt",
  myNodeNum: 0,
  chip: "", // eindeutige Nummer des Chips, bleibt immer gleich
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
const schutz = seitenSchutz(); // offene Seite nicht neu zeichnen, solange dort etwas geändert wird

// ---------- Verbindung ----------
// Gleich nach dem Verbinden geht die erste Frage manchmal verloren: ohne Antwort noch dreimal fragen
const kiraNachfragen = (device, cmd) => [4000, 9000, 16000].forEach((ms) => setTimeout(() => state.device === device && !state.kira && kiraSend(cmd), ms));
async function connect(kind) {
  try {
    setStatus("verbinde …");
    // "host": Verbindung des ThinkKira-Programms mitbenutzen
    const transport = kind === "host" ? await window.ThinkKiraHost.transport() : kind === "serial" ? await TransportWebSerial.create(115200) : await TransportWebBluetooth.create();
    const device = new MeshDevice(transport);
    Object.assign(state, { device, transport, transportKind: kind === "host" ? { serial: "USB", wlan: "WLAN", ble: "Bluetooth" }[window.ThinkKiraHost?.art] || "Programm" : kind === "serial" ? "USB" : "Bluetooth", config: {}, moduleConfig: {}, channels: [], messages: [], unread: 0, metadata: null, lastFrame: Date.now(), kira: null, mq: null, mqFrage: 0, nameEntwurf: null });
    state.nodes.clear();

    let gelesen = false;
    device.events.onDeviceStatus.subscribe((s) => {
      if (s === STATUS_CONFIGURED) {
        setStatus("verbunden");
        // Hier und nicht nach configure(): das wartet bis zu 60 s auf eine Bestätigung, die nie kommt
        if (gelesen) return;
        gelesen = true;
        setTimeout(() => state.device === device && kiraSend("kget"), 1500);
        kiraNachfragen(device, "kget");
        // Uhr des Geräts nach dem PC stellen (das GAT hat keine Funkuhr)
        device.setTime?.(Math.floor(Date.now() / 1000))?.catch?.(() => {});
      } else if (s === 2 && state.device === device && !state.closing) {
        closeConnection(device, transport);
        resetConnection("Verbindung verloren");
      } else if (s === 6) setStatus("lese Einstellungen …");
    });
    device.events.onFromRadio.subscribe(() => (state.lastFrame = Date.now()));
    device.events.onMyNodeInfo.subscribe((i) => {
      state.myNodeNum = i.myNodeNum;
      state.chip = chipNummer(i);
    });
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
    // Startet das Gerät gerade noch, geht die erste Anfrage verloren: nachfassen, bis etwas kommt
    const nachfassen = setInterval(() => {
      if (state.device !== device || state.status === "verbunden") return clearInterval(nachfassen);
      if (Date.now() - state.lastFrame > 4000) device.configure().catch(() => {});
    }, 5000);
    await device.configure();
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

// Nach dem Speichern startet das Gerät neu (nach etwa 7 s). 25 s lang jede Sekunde nachfragen; kommt 4 s nichts mehr,
// ist es ein Neustart: Verbindung sauber trennen. Im ThinkKira-Programm verbindet sich das Werkzeug von selbst wieder
// und liest dabei die gespeicherten Werte vom Gerät.
// still: das Gerät hat vielleicht schon eine neue Mesh-Nummer. Nichts mehr an die alte schicken (ginge sonst ins Funknetz),
// nur den Neustart (nach 7 s) abwarten.
async function watchReboot(dev, still) {
  if (still) await new Promise((r) => setTimeout(r, 7000));
  const t0 = Date.now();
  while (Date.now() - t0 < 25000) {
    if (state.device !== dev) return;
    if (!still && dev.queue?.queue?.every((q) => q.sent)) kiraSend("hb");
    await new Promise((r) => setTimeout(r, 1000));
    if (state.device === dev && Date.now() - state.lastFrame > 4000) {
      await closeConnection(dev, state.transport);
      resetConnection("Gerät startet neu. Verbindung getrennt. Bitte danach neu verbinden.");
      return;
    }
  }
}

function setStatus(s) {
  if (state.status === s) return renderSoon(); // z. B. meldet configure() „verbunden“ nach 60 s noch einmal
  state.status = s;
  render();
}
let renderTimer = 0;
// Auffrischen, weil etwas vom Gerät kam. Die offene Seite bleibt stehen, solange dort jemand tippt oder etwas geändert hat.
function renderSoon() {
  if (renderTimer) return;
  renderTimer = setTimeout(() => {
    renderTimer = 0;
    if (schutz.gedrueckt) return renderSoon(); // sonst geht der Klick verloren
    render(true);
  }, 150);
}
const toast = (t, bad = false) => showMsg(t, bad);

// ---------- Kira-Oberfläche (Port 287) ----------
let kiraBuf = {};
function kiraLine(t) {
  if (t.startsWith("k|info|") || t.startsWith("k|none")) return; // Kartenantworten (keine Karte am GAT562)
  if (t.startsWith("k|end|")) {
    state.kira = { ...kiraBuf, version: t.slice(6) };
    if (kiraBuf.mqttmask !== undefined && !state.mq) kiraSend("mqtt"); // MQTT gibt es erst ab dieser Firmware
    kiraBuf = {};
    renderSoon();
  } else if (t.startsWith("mq|")) {
    state.mq = mqttAntwort(t.split("|").slice(1));
    renderSoon();
  } else if (t.startsWith("k|ok|")) {
    toast("Gespeichert: " + (KIRA_NAMES[t.slice(5)] ?? t.slice(5)));
  } else if (t.startsWith("k|")) {
    const i = t.indexOf("=");
    if (i > 2) kiraBuf[t.slice(2, i)] = t.slice(i + 1);
  } else if (t.startsWith("P|")) {
    const [, la, lo] = t.split("|").map(Number);
    posWaiters.splice(0).forEach((r) => r(la || lo ? { lat: la / 1e7, lon: lo / 1e7 } : null));
  } else if (t === "x|ok") toast("Wetter ist auf dem Gerät (Seite „Wetter“).");
  else if (t.startsWith("err|")) toast("Gerät: " + t.slice(4), true);
}
const posWaiters = [];
// true, sobald der Befehl beim Gerät ist (siehe speichern.js)
const kiraSend = (cmd) => kiraBefehl(state.device, cmd);
// Vom Nutzer ausgelöst: sagt Bescheid, wenn es nicht geklappt hat
async function kiraSpeichern(cmd) {
  const ok = await kiraSend(cmd);
  if (!ok) toast(new TextEncoder().encode(cmd).length > 233 ? "Zu lang. Bitte kürzen und noch einmal speichern." : "Nicht gespeichert: Das Gerät nimmt keine Daten an.", true);
  return ok;
}
// Einstellungen neu vom Gerät lesen (z. B. ändert ein Energieprofil auch GPS und Bluetooth)
async function neuLesen(...bereiche) {
  const d = state.device;
  if (!d) return;
  const T = P.Admin.AdminMessage_ConfigType;
  for (const b of bereiche) d.getConfig(T[b.toUpperCase() + "_CONFIG"])?.catch?.(() => {});
  await geschrieben(d);
  await new Promise((r) => setTimeout(r, 600));
}

const KIRA_NAMES = { radio: "Funk", lang: "Sprache", lightoff: "Anzeige aus", beep: "Töne", replies: "Schnellantworten", soskey: "SOS-Taste", sostext: "SOS-Text", leds: "LED-Hinweise", profile: "Energie", alarm: "Wecker", mapfollow: "Karte folgt", nodeage: "Knoten ausblenden", sosdelay: "SOS-Countdown", sosrepeat: "SOS-Abstand", soschan: "SOS-Kanal", ledmask: "LED blinkt bei" };

// ---------- Speichern ----------
// einzeln: ohne Bündelung (begin/commit). Nötig beim Schlüssel: Danach hat das Gerät sofort eine neue Mesh-Nummer,
// ein „commit“ an die alte Nummer käme nicht mehr an.
async function withEdit(fn, einzeln) {
  const d = state.device;
  if (!d) return toast("Bitte zuerst das Gerät verbinden.", true);
  if (root?.querySelector(".is-invalid")) return toast("Bitte zuerst die rot markierten Felder prüfen.", true);
  const b = document.activeElement?.tagName === "BUTTON" ? document.activeElement : null;
  const label = b?.innerHTML;
  let ok = false; // Rückgabe: alles zum Gerät geschrieben
  if (b) {
    b.disabled = true;
    b.replaceChildren(el("span", { class: "spinner-border spinner-border-sm me-1", "aria-hidden": "true" }), "Speichere …");
  }
  try {
    // nicht auf Bestätigungen warten (kommen nicht immer): fertig, wenn alles zum Gerät geschrieben ist
    // Echte Fehler (z. B. zu groß für ein Paket) und Ablehnungen vom Gerät aber melden, nur „Timeout“ (3) nicht.
    let fehler = null;
    const quiet = (pr) =>
      pr?.catch?.((e) => {
        console.warn("Speichern:", e);
        if (e instanceof Error) fehler ??= e;
        else if (e?.error && e.error !== 3) fehler ??= deFehler("Das Gerät hat die Einstellung abgelehnt.");
      });
    if (!einzeln) quiet(d.beginEditSettings?.());
    quiet(fn(d));
    if (!einzeln) quiet(d.commitEditSettings());
    if (!(await geschrieben(d))) throw deFehler("Das Gerät nimmt keine Daten an.");
    if (fehler) throw fehler;
    toast("Gespeichert. Das Gerät übernimmt die Einstellungen (startet ggf. neu).");
    state.dirty = false;
    ok = true;
    watchReboot(d, einzeln);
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
  return ok;
}
// msg = Werte der gezeigten Seite. state.config kann inzwischen eine neue Antwort vom Gerät enthalten
const zeigen = (wo, section, msg) => (msg ? (wo[section] = msg) : wo[section]);
const saveConfig = (section, msg) =>
  section === "security"
    ? withEdit((d) => sicherheitSenden(d, zeigen(state.config, section, msg)), true)
    : withEdit((d) => d.setConfig(create(P.Config.ConfigSchema, { payloadVariant: { case: section, value: zeigen(state.config, section, msg) } })));
const saveModule = (section, msg) => withEdit((d) => d.setModuleConfig(create(P.ModuleConfig.ModuleConfigSchema, { payloadVariant: { case: section, value: zeigen(state.moduleConfig, section, msg) } })));

// ---------- Sicherung ----------
function backupObject() {
  const out = { thinkkira: 1, device: "gat562", created: new Date().toISOString(), chip: state.chip, config: {}, moduleConfig: {}, channels: [], owner: null };
  for (const [k, v] of Object.entries(state.config)) out.config[k] = toJson(P.Config.ConfigSchema, create(P.Config.ConfigSchema, { payloadVariant: { case: k, value: v } }));
  for (const [k, v] of Object.entries(state.moduleConfig))
    out.moduleConfig[k] = toJson(P.ModuleConfig.ModuleConfigSchema, create(P.ModuleConfig.ModuleConfigSchema, { payloadVariant: { case: k, value: v } }));
  out.telemetrieSenden = telemetrieAn(state.moduleConfig.telemetry);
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
  const { config, fremd } = ohneFremdeSchluessel(data, state.chip);
  const ok = await withEdit((d) => {
    const all = [];
    for (const j of Object.values(config)) all.push(d.setConfig(fromJson(P.Config.ConfigSchema, j)));
    for (const j of Object.values(data.moduleConfig ?? {})) all.push(d.setModuleConfig(mitTelemetrie(fromJson(P.ModuleConfig.ModuleConfigSchema, j), data.telemetrieSenden ?? telemetrieAn(state.moduleConfig.telemetry))));
    for (const j of data.channels ?? []) all.push(d.setChannel(fromJson(P.Channel.ChannelSchema, j)));
    if (data.owner) all.push(d.setOwner(fromJson(P.Mesh.UserSchema, data.owner)));
    return Promise.all(all);
  });
  if (ok && fremd) toast("Sicherung eingespielt. Die Mesh-Nummer dieses Geräts bleibt, damit nicht zwei Geräte dieselbe haben.");
}

// ---------- Mesh-Nummer ----------
const meshNummer = () => (state.myNodeNum ? "!" + (state.myNodeNum >>> 0).toString(16).padStart(8, "0") : "–");
async function neueMeshNummer() {
  const alt = state.config.security;
  if (!alt?.publicKey?.length) return toast("Das Gerät hat noch keinen Schlüssel. Bitte zuerst unter „Funk“ die Region wählen.", true);
  if (!confirm("Diesem Gerät eine neue Mesh-Nummer geben? Das Gerät startet neu. Andere sehen es dann als neues Gerät, die alte Nummer kommt nicht zurück. Name, Kanäle und Einstellungen bleiben.")) return;
  // Nur den privaten Schlüssel schicken: den öffentlichen und die Nummer rechnet das Gerät aus
  const neu = clone(P.Config.Config_SecurityConfigSchema, alt);
  neu.privateKey = neuerSchluessel();
  neu.publicKey = new Uint8Array();
  const ok = await withEdit((d) => sicherheitSenden(d, neu), true);
  if (ok) toast("Neue Mesh-Nummer wird übernommen. Das Gerät startet neu.");
}
const meshNummerBox = () =>
  group(
    "Mesh-Nummer",
    el("div", { class: "mb-2" }, "Jetzige Nummer: ", el("strong", {}, meshNummer())),
    hint("Jedes Gerät braucht eine eigene Nummer. Haben zwei Geräte dieselbe, gib einem davon hier eine neue."),
    btn("Neue Mesh-Nummer", neueMeshNummer, "outline-danger", "fa-random"),
  );

// ---------- Bausteine ----------
const icon = (name) => el("i", { class: "fas " + name + " me-1" });
const btn = (text, onclick, kind = "primary", ic) => el("button", { type: "button", class: "btn btn-sm btn-" + kind + " me-2 mt-2", onclick }, ic ? icon(ic) : null, text);
// „Für alle übernehmen“ (nur im ThinkKira-Programm mit mehreren verbundenen Geräten): fn(d) setzt die Einstellung
const fuerAlle = (was, fn) => fuerAlleKnopf({ was, hier: () => withEdit(fn), senden: einstellungen(fn), klasse: "me-2 mt-2" });
const configSetzen = (section, msg) => (d) => d.setConfig(create(P.Config.ConfigSchema, { payloadVariant: { case: section, value: zeigen(state.config, section, msg) } }));
const moduleSetzen = (section, msg) => (d) =>
  d.setModuleConfig(create(P.ModuleConfig.ModuleConfigSchema, { payloadVariant: { case: section, value: zeigen(state.moduleConfig, section, msg) } }));
const grid = (...cols) => el("div", { class: "row g-3 mb-3" }, ...cols.filter(Boolean).map((c) => el("div", { class: "col-lg-6" }, c)));
const hint = (t) => el("div", { class: "form-text mb-2" }, t);
const hex = (n) => "!" + (n >>> 0).toString(16).padStart(8, "0");

// Was es beim GAT562 nicht gibt oder fest ist: ausblenden
const HIDE = {
  device: ["buttonGpio", "buzzerGpio", "doubleTapAsButtonPress", "disableTripleClick", "ledHeartbeatDisabled"],
  position: ["fixedPosition", "rxGpio", "txGpio", "gpsEnGpio"],
  // Schlafzeiten und Stromsparmodus wirken nur auf ESP32, das GAT562 spart über das Energieprofil (Seite ThinkKira)
  power: ["adcMultiplierOverride", "deviceBatteryInaAddress", "powermonEnables", "isPowerSaving", "waitBluetoothSecs", "sdsSecs", "lsSecs", "minWakeSecs"],
  // eigene Oberfläche: nur „Bild drehen“ wirkt, der Rest steht auf der Seite ThinkKira und im Designer
  display: ["screenOnSecs", "gpsFormat", "autoScreenCarouselSecs", "compassNorthTop", "units", "displaymode", "headingBold", "use12hClock", "oled", "compassOrientation", "wakeOnTapOrMotion", "useLongNodeName", "enableMessageBubbles"],
  lora: ["paFanDisabled"],
};
// Von den Meshtastic-Modulen ist nur Telemetrie eingebaut (MESHTASTIC_EXCLUDE_… in variants/…/platformio.ini), davon nur die Gerätewerte
const MODULE = ["telemetry"];
const HIDE_TELEMETRIE = ["environmentUpdateInterval", "environmentMeasurementEnabled", "environmentScreenEnabled", "environmentDisplayFahrenheit", "airQualityEnabled", "airQualityInterval", "airQualityScreenEnabled", "powerMeasurementEnabled", "powerUpdateInterval", "powerScreenEnabled", "healthMeasurementEnabled", "healthUpdateInterval", "healthScreenEnabled"];
const HINTS = {
  lora: "Für Deutschland: Region EU_868. Sendeleistung höchstens 22 dBm am Chip, die Endstufe macht daraus bis 30 dBm (1 W). Nie ohne Antenne senden.",
  position: "GPS: Quectel L76K im Gerät.",
  power: "Akku 2500 mAh. Das Energieprofil stellst du auf der Seite „ThinkKira“ ein.",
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
  { id: "weather", title: "Wetter", ic: "fa-cloud-sun-rain" },
  { id: "channels", title: "Kanäle", ic: "fa-comments" },
  { id: "cfg:lora", title: "Funk", ic: "fa-broadcast-tower" },
  { id: "cfg:position", title: "GPS", ic: "fa-map-marker-alt" },
  { id: "cfg:power", title: "Energie", ic: "fa-battery-three-quarters" },
  { id: "cfg:bluetooth", title: "Bluetooth", ic: "fa-mobile-alt" },
  { id: "cfg:display", title: "Anzeige", ic: "fa-tv" },
  { id: "cfg:security", title: "Sicherheit", ic: "fa-lock" },
  { id: "mqtt", title: "MQTT", ic: "fa-cloud", wenn: () => !!state.mq },
  { id: "modules", title: "Module", ic: "fa-puzzle-piece" },
  { id: "system", title: "System", ic: "fa-cog" },
];

// ---------- Einstellungen im ThinkKira-Programm (einstellungen.js) ----------
const configSchema = (section) => P.Config.ConfigSchema.fields.find((f) => f.localName === section).message;
const ENERGIE = { 0: "Wandern", 1: "Basis", 2: "Nur Nachrichten", 3: "Maximal sparen", 4: "Automatik", 255: "Eigene Einstellungen" };
function modulNamen(nurAktive) {
  return P.ModuleConfig.ModuleConfigSchema.fields
    .filter((f) => state.moduleConfig[f.localName] && MODULE.includes(f.localName))
    .filter((f) => {
      if (!nurAktive) return true;
      const m = state.moduleConfig[f.localName];
      // Telemetrie hat kein „Aktiv“, sondern je Messung einen eigenen Schalter
      return telemetrieAn(m) || Object.entries(m).some(([k, v]) => k.endsWith("Enabled") && v === true);
    })
    .map((f) => SECTION_LABELS[f.localName] ?? f.localName);
}
async function sicherungEinspielen() {
  const f = await dateiWaehlen("application/json,.json");
  if (!f || !confirm(`Sicherung „${f.name}“ einspielen? Die jetzigen Einstellungen werden überschrieben.`)) return;
  try {
    await restoreBackup(f);
  } catch (e) {
    console.error(e);
    toast("Keine gültige Sicherung", true);
  }
}
const frage = (text, fn) => () => confirm(text) && fn();
function gruppen() {
  const C = P.Config;
  const c = state.config;
  const k = state.kira;
  const wert = (section, fn) => (c[section] ? fn(c[section]) : "wird gelesen …");
  const cfg = (section, titel, ic, fn) => ({ id: "cfg:" + section, titel, ic, wert: wert(section, fn), suche: [...feldNamen(configSchema(section), HIDE[section]), ...({ security: ["Mesh-Nummer"], position: ["Fester Standort"] }[section] ?? [])] });
  const me = state.nodes.get(state.myNodeNum);
  const akku = me?.deviceMetrics?.batteryLevel;
  const andere = [...state.nodes.keys()].filter((n) => n !== state.myNodeNum).length; // ohne das eigene Gerät, wie auf der Seite „Knoten“
  const module = modulNamen(true);
  const [weckerAn, weckZeit] = (k?.alarm ?? "").split(",").map(Number);
  const wecker = weckerAn ? `Wecker ${String(Math.floor(weckZeit / 100)).padStart(2, "0")}:${String(weckZeit % 100).padStart(2, "0")}` : "Kein Wecker an";
  const kiraSchalter = (id, titel, ic, key) => ({
    id,
    titel,
    ic,
    an: k?.[key] === "1",
    setzen: async (an) => {
      if (await kiraSpeichern(`kset|${key}=${an ? 1 : 0}`)) state.kira = { ...state.kira, [key]: an ? "1" : "0" };
    },
  });
  return [
    {
      titel: "Einstellungen",
      zeilen: [
        { id: "device", titel: "Gerät und Name", ic: "fa-microchip", wert: wert("device", (d) => werte(me?.user?.longName, enumText(C.Config_DeviceConfig_RoleSchema, d.role))), suche: ["Name", "Kurzname", ...feldNamen(configSchema("device"), HIDE.device)] },
        { id: "kira", titel: "ThinkKira", ic: "fa-sliders-h", wert: k ? werte(k.radio === "kira" ? "Kira-Funk" : "Meshtastic-Netz", wecker) : "wird gelesen …", suche: ["Funkmodus", "Sprache", "Anzeige aus nach", "Töne", "LED-Hinweise", "Karte folgt der Position", "SOS", "Wecker", "Schnellantworten"] },
        cfg("lora", "Funk (LoRa)", "fa-broadcast-tower", (l) => werte(enumText(C.Config_LoRaConfig_RegionCodeSchema, l.region), l.usePreset ? enumText(C.Config_LoRaConfig_ModemPresetSchema, l.modemPreset) : "Eigene Werte")),
        { id: "channels", titel: "Kanäle", ic: "fa-comments", wert: `${state.channels.filter((ch) => ch && ch.role !== 0).length} aktiv`, suche: ["Schlüssel (PSK)", "Kanalname", "Positionsgenauigkeit"] },
        cfg("bluetooth", "Bluetooth", "fa-mobile-alt", (b) => (b.enabled ? werte("An", enumText(C.Config_BluetoothConfig_PairingModeSchema, b.mode)) : "Aus")),
        cfg("position", "GPS", "fa-map-marker-alt", (p) => werte(enumText(C.Config_PositionConfig_GpsModeSchema, p.gpsMode), p.fixedPosition ? "feste Position" : "")),
        cfg("power", "Energie", "fa-battery-three-quarters", () => werte(ENERGIE[k?.profile], akku > 100 ? "lädt (USB)" : akku >= 0 ? `Akku ${akku} %` : "")),
        cfg("display", "Anzeige", "fa-tv", (d) => (d.flipScreen ? "Bild gedreht" : "Normal")),
        cfg("security", "Sicherheit", "fa-lock", (s) => (s.publicKey?.length ? "Schlüssel vorhanden" : "Kein Schlüssel")),
        ...(state.mq ? [{ id: "mqtt", titel: "MQTT", ic: "fa-cloud", wert: mqttWert(state), suche: ["Server", "Broker", "Senden", "Holen", "Uhrzeit"] }] : []),
        { id: "modules", titel: "Module", ic: "fa-puzzle-piece", wert: module.length ? module.join(", ") : "Keins aktiv", suche: modulNamen(false) },
      ],
    },
    {
      titel: "Mesh und Alltag",
      zeilen: [
        { id: "messages", titel: "Nachrichten", ic: "fa-envelope", neu: state.unread, wert: state.unread ? `${state.unread} neu` : "Keine neuen" },
        { id: "nodes", titel: "Knoten", ic: "fa-users", wert: andere ? `${andere} ${andere === 1 ? "anderer" : "andere"}` : "Noch keine anderen" },
        { id: "weather", titel: "Wetter", ic: "fa-cloud-sun-rain", wert: wxCfg().server ? "WeatherNow eingetragen" : "Noch nicht eingerichtet", suche: ["WeatherNow", "API-Token", "Ort"] },
      ],
    },
    {
      titel: "Direkt schalten",
      zeilen: k || !state.device ? [kiraSchalter("sw:ton", "Töne", "fa-volume-up", "beep"), kiraSchalter("sw:led", "Blaue LED", "fa-lightbulb", "leds")] : [],
    },
    {
      titel: "Sichern und Wiederherstellen",
      zeilen: [
        { id: "a:sichern", titel: "Einstellungen sichern", ic: "fa-download", wert: "Als Datei speichern", suche: ["Backup"], aktion: downloadBackup },
        { id: "a:laden", titel: "Sicherung einspielen", ic: "fa-upload", wert: "Aus einer Datei", suche: ["Backup"], aktion: sicherungEinspielen },
      ],
    },
    {
      titel: "Fortgeschritten",
      zeilen: [
        { id: "info", titel: "Geräte-Info", ic: "fa-file-alt", wert: firmwareText(), suche: ["Firmware", "Knoten-Nr."] },
        { id: "a:neustart", titel: "Neustart", ic: "fa-redo", wert: "Gerät startet neu", aktion: frage("Gerät jetzt neu starten?", () => state.device?.reboot(2)) },
        { id: "a:aus", titel: "Ausschalten", ic: "fa-power-off", wert: "Einschalten mit der Taste am Gerät", aktion: frage("Gerät ausschalten? Einschalten danach mit der Taste am Gerät.", () => state.device?.shutdown(2)) },
        { id: "a:knoten", titel: "Knotenliste leeren", ic: "fa-users-slash", gefahr: true, wert: "Vergisst alle bekannten Knoten", aktion: frage("Alle bekannten Knoten vergessen?", () => state.device?.resetNodes()) },
        { id: "a:werk", titel: "Werkseinstellungen", ic: "fa-exclamation-triangle", gefahr: true, wert: "Setzt alle Einstellungen zurück", aktion: frage("Alle Einstellungen zurücksetzen? Kanäle und Name gehen verloren.", () => state.device?.factoryResetConfig()) },
        { id: "a:alles", titel: "Komplett auf Werkszustand", ic: "fa-trash", gefahr: true, wert: "Löscht auch Schlüssel und Knoten", aktion: frage("Wirklich ALLES löschen (auch Schlüssel und Knoten)?", () => state.device?.factoryResetDevice()) },
      ],
    },
  ].filter((g) => g.zeilen.length);
}

// Laufende Firmware: ThinkKira-Version; ohne ThinkKira steht „Meshtastic“ davor, damit die Nummern nicht verwechselt werden
const firmwareText = () =>
  state.kira?.version ? "ThinkKira " + state.kira.version : state.metadata?.firmwareVersion ? "Meshtastic " + state.metadata.firmwareVersion : null;

function infoRow() {
  const me = state.nodes.get(state.myNodeNum);
  const item = (label, value) => el("div", { class: "col-6 col-md-3" }, el("div", { class: "small text-muted" }, label), el("div", { class: "fw-bold" }, value));
  const bat = me?.deviceMetrics?.batteryLevel;
  return el(
    "div",
    { class: "row g-2 mb-3" },
    item("Name", me?.user?.longName ?? "–"),
    item("Knoten-Nr.", state.myNodeNum ? hex(state.myNodeNum) : "–"),
    item("Firmware", firmwareText() ?? "–"),
    item("Akku", bat ? (bat > 100 ? "lädt (USB)" : bat + " %") : "–"),
  );
}

async function nameSpeichern(user) {
  user.longName = user.longName.trim();
  user.shortName = user.shortName.trim();
  if (!user.longName || !user.shortName) return toast("Bitte beide Namen eingeben.", true); // leer behält die Firmware den alten
  if (!(await withEdit((d) => d.setOwner(user)))) return;
  // Das Gerät schickt den eigenen Namen erst nach dem Neustart wieder: bis dahin hier übernehmen
  const me = state.nodes.get(state.myNodeNum);
  if (me) me.user = clone(P.Mesh.UserSchema, user);
  state.nameEntwurf = null;
  window.ThinkKiraHost?.nameGeaendert?.(user.longName);
  renderSoon();
}

function pageDevice() {
  const me = state.nodes.get(state.myNodeNum);
  let nameBox = null;
  if (me?.user) {
    // Entwurf behalten: die Seite wird auch neu gezeichnet, wenn etwas vom Gerät kommt
    const user = state.nameEntwurf ?? clone(P.Mesh.UserSchema, me.user);
    nameBox = group(
      "Name",
      hint("Langer Name bis 24 Zeichen, Kurzname 4 Zeichen, Umlaute zählen doppelt. Erscheint im Funknetz und auf dem Display."),
      renderMessage(P.Mesh.UserSchema, user, { skip: ["id", "macaddr", "hwModel", "publicKey", "role", "isUnmessagable"], onChange: () => (state.nameEntwurf = user) }),
      btn("Name speichern", () => nameSpeichern(user), "primary", "fa-save"),
    );
  }
  return el("div", {}, grid(nameBox, configBox("device")));
}

function configBox(section) {
  const msg = state.config[section];
  if (!msg) return group(SECTION_LABELS[section] ?? section, el("div", { class: "text-muted small" }, "Noch nicht vom Gerät geladen."));
  const schema = P.Config.ConfigSchema.fields.find((f) => f.localName === section).message;
  // Im ThinkKira-Programm die Funk-Seite in Abschnitte teilen
  if (section === "lora" && window.ThinkKiraHost) {
    const teile = funkAbschnitte(schema, HIDE.lora);
    const speichern = el(
      "div",
      { class: "tk-e-knoepfe" },
      btn("Speichern", () => saveConfig(section, msg), "primary", "fa-save"),
      fuerAlle(SECTION_LABELS[section], configSetzen(section, msg)),
    );
    const seite = el("div", {}, ...teile.map(([titel, skip], i) => group(titel, i ? null : hint(HINTS.lora), renderMessage(schema, msg, { skip }))), speichern);
    seite.addEventListener("change", () => (state.dirty = true));
    return seite;
  }
  const box = group(
    SECTION_LABELS[section] ?? section,
    HINTS[section] ? hint(HINTS[section]) : null,
    renderMessage(schema, msg, { skip: HIDE[section] ?? [] }),
    btn("Speichern", () => saveConfig(section, msg), "primary", "fa-save"),
    // WLAN (Adresse, Passwort) und Sicherheit (Schlüssel) gehören zu genau einem Gerät
    ["network", "security"].includes(section) ? null : fuerAlle(SECTION_LABELS[section] ?? section, configSetzen(section, msg)),
  );
  box.addEventListener("change", () => (state.dirty = true));
  return box;
}

function pageChannels() {
  const boxes = [];
  for (let i = 0; i < 8; i++) {
    const ch = state.channels[i];
    if (!ch) continue;
    boxes.push(group(`Kanal ${i}${i === 0 ? " (primär)" : ""}`, renderMessage(P.Channel.ChannelSchema, ch, { skip: ["index", "uplinkEnabled", "downlinkEnabled"] }), btn(`Kanal ${i} speichern`, () => withEdit((d) => d.setChannel((state.channels[i] = ch))), "primary", "fa-save")));
  }
  const alle = fuerAlle("Alle Kanäle (Namen, Schlüssel, Einstellungen)", (d) => state.channels.forEach((ch) => ch && d.setChannel(ch)));
  return el("div", {}, alle ? el("div", { class: "mb-2" }, alle) : null, hint("Kanal 0 ist der Hauptkanal. Rolle „Disabled“ schaltet einen Kanal aus. Gleicher Name und Schlüssel = gleicher Kanal wie die anderen."), grid(...boxes));
}

function pageModules() {
  const boxes = [];
  for (const f of P.ModuleConfig.ModuleConfigSchema.fields) {
    const msg = state.moduleConfig[f.localName];
    if (!msg || !MODULE.includes(f.localName)) continue;
    boxes.push(group(SECTION_LABELS[f.localName] ?? f.localName, ...neueFelder(f.localName, msg), renderMessage(f.message, msg, { skip: HIDE_TELEMETRIE }), btn("Speichern", () => saveModule(f.localName, msg), "primary", "fa-save"), fuerAlle(SECTION_LABELS[f.localName] ?? f.localName, moduleSetzen(f.localName, msg))));
  }
  return grid(...boxes);
}

function pageKira() {
  const k = state.kira;
  if (!k)
    return grid(group("ThinkKira", el("div", { class: "text-muted small" }, "Einstellungen werden geladen … (ab Firmware 0.5.0)"), btn("Neu laden", () => (schutz.frei(), kiraSend("kget")), "outline-secondary", "fa-sync")));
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
  // Ab 0.9.22: Countdown, Abstand und Kanal für SOS, LED je Ereignis, Anzeige aus nach 2 oder 10 min
  const neu = k.sosdelay !== undefined;
  const zahlen = [];
  const zahl = (key, label, min, max) => {
    const i = el("input", { type: "number", class: "form-control form-control-sm", min: String(min), max: String(max), step: "1", value: f[key], oninput: (e) => (f[key] = e.target.value) });
    zahlen.push(i);
    return row(label, i);
  };
  const LED_WANN = [[1, "Nachricht"], [4, "SOS"], [2, "Ziel erreicht"], [8, "GPS hat eine Position"], [16, "Track läuft"], [32, "Akku unter 15 %"]];
  const ledSchalter = ([bit, label]) => {
    const i = el("input", { type: "checkbox", class: "form-check-input me-1", checked: f.ledmask & bit ? "" : null, onchange: () => (f.ledmask = i.checked ? f.ledmask | bit : f.ledmask & ~bit) });
    return el("div", { class: "form-check" }, el("label", { class: "form-check-label small" }, i, label));
  };
  const save = async () => {
    if (zahlen.some((i) => !i.value || !i.checkValidity())) return toast("SOS: Countdown 0–30 s, Wiederholen 30–3600 s, Kanal 0–7.", true);
    f.replies = replies.value.split("\n").map((x) => x.trim().replace(/[;|]/g, ",")).filter(Boolean).join(";");
    if (new TextEncoder().encode(f.replies).length > 169) return toast("Schnellantworten: zusammen höchstens 169 Zeichen.", true);
    const [h, m] = alarmTime.value.split(":").map(Number);
    f.alarm = `${alarmOn.checked ? 1 : 0},${(h || 0) * 100 + (m || 0)},${f._days}`;
    const keys = ["lang", "lightoff", "beep", "replies", "soskey", "sostext", "leds", "alarm", "profile", "radio", "mapfollow", "nodeage", ...(neu ? ["sosdelay", "sosrepeat", "soschan", "ledmask"] : []), ...(k.battnote === undefined ? [] : ["battnote"])].filter((x) => String(f[x]) !== String(state.kira[x])); // Stand jetzt, nicht beim Öffnen der Seite
    if (!keys.length) return toast("Keine Änderungen.");
    for (const x of keys) {
      if (!(await kiraSpeichern(`kset|${x}=${f[x]}`))) return;
    }
    state.kira = { ...state.kira, ...Object.fromEntries(keys.map((x) => [x, String(f[x])])) };
    renderSoon();
    if (keys.includes("radio") || keys.includes("profile")) watchReboot(state.device);
    // Das Profil ändert auch GPS und Bluetooth: neu lesen, sonst setzt „Speichern“ dort alte Werte zurück
    if (keys.includes("profile")) await neuLesen("position", "bluetooth");
  };
  return grid(
    group(
      "Bedienung",
      hint("Einstellungen der ThinkKira-Oberfläche am Gerät (Firmware " + (k.version ?? "?") + ")."),
      row("Funk (Gerät startet neu)", sel("radio", [["kira", "Kira-Funk"], ["meshtastic", "Meshtastic"]])),
      row("Sprache", sel("lang", [["de", "Deutsch"], ["en", "English"]])),
      row("Anzeige aus nach", sel("lightoff", neu ? [[0, "15 s"], [1, "30 s"], [2, "1 min"], [5, "2 min"], [3, "5 min"], [6, "10 min"], [4, "nie"]] : [[0, "15 s"], [1, "30 s"], [2, "1 min"], [3, "5 min"], [4, "nie"]])),
      row("Töne", sel("beep", [[1, "an"], [0, "aus"]])),
      row("LED-Hinweise (blau)", sel("leds", [[1, "an"], [0, "aus"]])),
      ...(neu ? [el("div", { class: "form-label small mb-0" }, "LED blinkt bei"), ...LED_WANN.map(ledSchalter)] : []),
      row("Energie", sel("profile", [[255, "Eigene Einstellungen"], [0, "Wandern (GPS 30 s)"], [1, "Basis (GPS 5 min)"], [2, "Nur Nachrichten (GPS aus)"], [3, "Maximal sparen (GPS und Bluetooth aus)"], [4, "Automatisch (GPS je nach Nutzung und Akku)"]])),
      k.battnote === undefined ? null : row("Akku-Hinweis: nach 4 Stunden am Strom „bitte abstecken“ zeigen", sel("battnote", [[1, "an"], [0, "aus"]])),
      row("Karte folgt der Position", sel("mapfollow", [[0, "immer"], [1, "erst am Rand"], [2, "nie"]])),
      k.nodeage === undefined ? null : row("Knoten ausblenden nach (nicht gehört seit)", sel("nodeage", [[1, "1 Stunde"], [6, "6 Stunden"], [24, "24 Stunden"], [72, "3 Tagen"], [168, "7 Tagen"], [0, "nie"]])),
    ),
    group(
      "SOS und Wecker",
      row(neu ? "SOS-Taste (lang drücken)" : "SOS-Taste (lang drücken, 5 s Countdown)", sel("soskey", [[1, "# lang"], [2, "* lang"], [3, "0 lang"], [0, "aus"]])),
      row("SOS-Text", txt("sostext", 40)),
      ...(neu ? [zahl("sosdelay", "SOS-Countdown (0–30 s)", 0, 30), zahl("sosrepeat", "SOS wiederholen alle (30–3600 s)", 30, 3600), zahl("soschan", "SOS-Kanal (0–7)", 0, 7)] : []),
      el("div", { class: "form-check mb-1" }, el("label", { class: "form-check-label small" }, alarmOn, "Wecker an")),
      row("Weckzeit", alarmTime),
      row("Tage", alarmDays),
    ),
    group("Schnellantworten", hint("Eine Antwort pro Zeile, zusammen höchstens 169 Zeichen. Am Gerät: Nachrichten → Mitte."), replies,
      btn("Alles speichern", save, "primary", "fa-save"), btn("Neu laden", () => (schutz.frei(), kiraSend("kget")), "outline-secondary", "fa-sync")),
  );
}

// ---------- Wetter (WeatherNow-Server, format=kira) ----------
// Holt das Wetter für die Position des Geräts über firmware.php (der Server hat ein eigenes Zertifikat; im ThinkKira-Programm
// beantwortet quelle.js diese Adresse). Hat das Gerät keine Position, gilt der eingetragene Ort. Schickt die
// Kurzzeile per „wx|W1|…“ ans Gerät. Unterwegs kann das Wetter auch per Funk kommen (Port 288).
const WX_KEY = "thinkkira-gat-weather";
const wxCfg = () => {
  try {
    return JSON.parse(localStorage.getItem(WX_KEY)) || {};
  } catch {
    return {};
  }
};
function devicePos() {
  return new Promise((res) => {
    posWaiters.push(res);
    kiraSend("pos");
    setTimeout(() => {
      const i = posWaiters.indexOf(res);
      if (i >= 0) posWaiters.splice(i, 1), res(undefined);
    }, 4000);
  });
}
function pageWeather() {
  const c = wxCfg();
  const input = (v, ph, type = "text") => el("input", { class: "form-control form-control-sm", type, value: v ?? "", placeholder: ph, autocomplete: "off" });
  const server = input(c.server, "https://adresse:8780");
  const token = input(c.token, "wn_…", "password");
  const ort = input(c.ort, "Potsdam oder 52.3906, 13.0645");
  const out = el("pre", { class: "small bg-body-secondary border rounded p-2 mb-0", hidden: state.wxLine ? null : "" }, state.wxLine ?? "");
  const leer = hint("Noch nichts gesendet.");
  leer.hidden = !!state.wxLine;
  // Angaben prüfen und merken. Geht immer, auch ohne GPS-Position. zeit: Nach „Speichern“ gilt ein neues Server-Zertifikat
  const merken = (neu) => {
    const cfg = { server: server.value.trim().replace(/\/+$/, ""), token: token.value.trim(), ort: ort.value.trim() };
    if (!/^https?:\/\/[^\s/]+$/.test(cfg.server)) return toast("Bitte die Server-Adresse eintragen, zum Beispiel https://adresse:8780.", true);
    if (!/^[\w-]{8,100}$/.test(cfg.token)) return toast("Bitte den API-Token eintragen (beginnt mit wn_).", true);
    const alt = wxCfg();
    cfg.zeit = neu || !alt.zeit || alt.server !== cfg.server ? Date.now() : alt.zeit;
    localStorage.setItem(WX_KEY, JSON.stringify(cfg));
    renderSoon();
    return cfg;
  };
  const fetchSend = async () => {
    const cfg = merken(false);
    if (!cfg) return;
    if (!state.device) return toast("Bitte zuerst das Gerät verbinden.", true);
    let pos = await devicePos();
    if (!pos) {
      const p = state.nodes.get(state.myNodeNum)?.position;
      if (p?.latitudeI || p?.longitudeI) pos = { lat: p.latitudeI / 1e7, lon: p.longitudeI / 1e7 };
    }
    pos ??= koordinaten(cfg.ort) ?? (cfg.ort ? { ort: cfg.ort } : null);
    if (!pos) {
      ort.focus();
      return toast("Gespeichert. Das Gerät hat noch keine Position: Bitte unter „Ort“ eintragen, für welchen Ort das Wetter geholt werden soll.", true);
    }
    try {
      // Im ThinkKira-Programm ist import.meta.url eine blob-Adresse, dort steht die Quelle am Element
      const url = new URL(root?.dataset.firmware || import.meta.url, location.href);
      url.search = "?weather=1";
      const { server, token, zeit } = cfg;
      const r = await fetch(url.href, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ server, token, zeit, ...pos }) });
      const t = (await r.text()).trim();
      if (!r.ok || !t.startsWith("W1|")) return toast("Wetter: " + (t || "HTTP " + r.status), true);
      state.wxLine = t;
      out.textContent = t;
      out.hidden = false;
      leer.hidden = true;
      await kiraSpeichern("wx|" + t);
    } catch (e) {
      toast("Wetter: " + fehlerText(e), true);
    }
  };
  return grid(
    group(
      "WeatherNow",
      hint("Holt das Wetter von deinem WeatherNow-Server und zeigt es am Gerät auf der Seite „Wetter“. Es gilt die Position des Geräts. Hat es keine, gilt der Ort, den du hier einträgst."),
      el("div", { class: "mb-2" }, el("label", { class: "form-label small mb-0" }, "Server-Adresse"), server),
      el("div", { class: "mb-2" }, el("label", { class: "form-label small mb-0" }, "API-Token"), token),
      hint("Token in der AMP-Konsole des WeatherNow-Servers anlegen: apitoken neu thinkkira. Adresse, Token und Ort bleiben nur auf diesem PC oder Handy."),
      el("div", { class: "mb-2" }, el("label", { class: "form-label small mb-0" }, "Ort, wenn das Gerät keine Position hat"), ort),
      btn("Speichern", () => merken(true) && toast("Gespeichert."), "primary", "fa-save"),
      ortenKnopf(ort, toast),
      btn("Wetter holen und ans Gerät senden", fetchSend, "outline-primary", "fa-cloud-download-alt"),
    ),
    group("Zuletzt gesendet", out, leer),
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
      hint("Firmware-Update: im Tab „Loader“, ganz ohne Knopf und ohne Laufwerk."),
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
  if (state.unread) {
    state.unread = 0;
    renderSoon(); // Zahl in der Liste auch gleich zurücksetzen
  }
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

// Live-Standort: Das GAT hat kein WLAN, senden übernimmt das ThinkKira-Programm. Die Felder kommen deshalb von dort.
function liveBox() {
  const z = window.ThinkKiraHost?.appZeilen?.().find((x) => x.id === "app:live");
  if (!z) return null;
  return group(z.titel, z.kasten ? z.kasten({ sagen: toast, danach: render }) : btn("Live-Standort einstellen", z.aktion, "primary", "fa-tower-broadcast"));
}

function pageContent() {
  const p = state.page;
  if (p === "device") return pageDevice();
  if (p === "messages") return pageMessages();
  if (p === "nodes") return pageNodes();
  if (p === "channels") return pageChannels();
  if (p === "mqtt") return mqttSeite({ state, weg: "programm", btn, grid, toast, withEdit, kiraSend, kiraSpeichern });
  if (p === "info") return infoRow();
  if (p === "cfg:lora" && window.ThinkKiraHost) return configBox("lora"); // hat eigene Abschnitte
  if (p.startsWith("cfg:")) return grid(configBox(p.slice(4)), p === "cfg:security" ? meshNummerBox() : p === "cfg:position" ? festerStandortBox({ state, toast, renderSoon }) : null, p === "cfg:position" ? liveBox() : null);
  if (p === "modules") return pageModules();
  if (p === "kira") return pageKira();
  if (p === "weather") return pageWeather();
  if (p === "system") return pageSystem();
  return null;
}

function render(hintergrund = false) {
  if (!root) return;
  schutz.an(root);
  const auswahlOffen = schutz.tippt && document.activeElement.tagName === "SELECT"; // Nachrichten: Entwurf bleibt von selbst
  const still = hintergrund && !!state.device && (state.page === "messages" ? auswahlOffen : schutz.geaendert || schutz.tippt);
  if (!still) schutz.frei();
  else if (!schutz.geaendert) setTimeout(renderSoon, 500); // Cursor steht nur im Feld: später nachholen
  if (still && !window.ThinkKiraHost) return;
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
  const go = (id) => ((state.page = id), render());
  if (window.ThinkKiraHost) return einstellungenZeigen(root, { oben: kids, aus: !connected, gruppen: gruppen(), seite: state.page, go, content: pageContent, still, leise: renderSoon, rerender: render });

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
    const pick = el("select", { class: "form-select mb-3 d-md-none", "aria-label": "Bereich wählen", onchange: (e) => go(e.target.value) });
    for (const pg of PAGES.filter((x) => !x.wenn || x.wenn())) pick.append(el("option", { value: pg.id, selected: state.page === pg.id ? "" : null }, pg.title + (pg.id === "messages" && state.unread ? ` (${state.unread} neu)` : "")));
    const nav = el("ul", { class: "nav nav-pills flex-wrap gap-1 mb-3 d-none d-md-flex" });
    for (const pg of PAGES.filter((x) => !x.wenn || x.wenn()))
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
