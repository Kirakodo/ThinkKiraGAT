// ThinkKira GAT Loader – oben die Geräte-Leiste (USB) mit
// „Installieren / Aktualisieren“, „Gerät auslesen“, „Backup erstellen“, „Backup zurückspielen“, darunter
// Firmware-Auswahl und „Gerät vorher komplett löschen“ (standardmäßig aus).
// Das GAT562 (nRF52840) hat keinen erreichbaren Reset-Knopf und kein WLAN. Daher:
// - Installieren: 1200-Baud-Touch → Bootloader → serielles Nordic-DFU mit der OTA-ZIP (dfu.js), ganz ohne Knopf.
// - Löschen, Backup, Zurückspielen: Gerät per Meshtastic-Befehl als USB-Laufwerk öffnen (UF2) und dort lesen/schreiben.
// Einbau: <div id="tk-gat-loader" data-firmware="/pfad/zu/firmware.php"></div> + dieses Modul + CSS.
// SPDX-License-Identifier: GPL-3.0-only
import "./shim.js";
import "./loader.css";
import { MeshDevice, Protobuf } from "@meshtastic/core";
import { TransportSerial, closePort } from "./serial.js";
import { fehlerText, deFehler } from "./form.js";
import { deviceBar, showMsg } from "./devicebar.js";
import { el, download } from "./ui.js";
import { touch1200, waitBootPort, readDfuZip, flashDfu, BOOT_VID } from "./dfu.js";

const KIRA_PORT = 287; // Befehle der ThinkKira-Oberfläche
const OTA = "thinkkira-gat-ota.zip";
const UF2 = "thinkkira-gat.uf2";
const ERASE = "thinkkira-gat-erase.uf2";
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const within = (p, ms = 3000) => Promise.race([Promise.resolve(p), sleep(ms)]);
const icon = (n) => el("i", { class: "fas fa-" + n + " me-1" });

let root, fw, manifest;
let busy = false;
let dev = null; // { port, vid, pid }
let panelOpen = true;
const ui = {};
const canSerial = typeof navigator !== "undefined" && "serial" in navigator;
const canDrive = typeof window !== "undefined" && "showDirectoryPicker" in window;

// ---------- Anzeige ----------
function setStatus(text, kind = "") {
  const cls = { ok: "alert alert-success", bad: "alert alert-danger", warn: "alert alert-warning" }[kind] || "text-muted";
  ui.status.className = "mt-3 mb-0 " + cls;
  ui.status.textContent = text;
  if (kind === "ok" || kind === "bad") showMsg(text, kind === "bad");
}
function setProgress(pct, done = false) {
  ui.progress.hidden = pct <= 0;
  ui.pbar.className = done ? "progress-bar bg-success" : "progress-bar progress-bar-striped progress-bar-animated";
  ui.pbar.style.width = pct + "%";
  ui.pbar.textContent = pct + " %";
}
function setBusy(b) {
  busy = b;
  const src = ui.src?.value || "tk:latest";
  ui.btn.disabled = b || !canSerial || (src.startsWith("tk:") && !manifest) || (src === "file" && !ui.own.files?.[0]);
  ui.read.disabled = b || !canSerial;
  ui.backup.disabled = b || !canSerial || !canDrive;
  ui.restore.disabled = b || !canSerial || !canDrive;
  if (ui.langBtn) ui.langBtn.disabled = b || !canSerial;
}

let lastInfo = [];
function showInfo(sections) {
  lastInfo = sections;
  ui.info.replaceChildren(
    ...(sections.length
      ? [
          el("h6", { class: "fw-bold mt-4" }, "Geräte-Infos"),
          el(
            "div",
            { class: "row g-3" },
            ...sections.map(([title, rows]) =>
              el(
                "div",
                { class: "col-lg-6" },
                el(
                  "fieldset",
                  { class: "border rounded p-3 h-100" },
                  el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, title),
                  el("table", { class: "table table-sm mb-0" }, el("tbody", {}, ...rows.map(([k, v]) => el("tr", {}, el("th", { class: "fw-normal text-muted w-50" }, k), el("td", {}, String(v)))))),
                ),
              ),
            ),
          ),
        ]
      : []),
  );
  renderBar();
}

// Ein Schritt braucht einen neuen Klick (Chrome erlaubt Anschluss- und Laufwerk-Auswahl nur direkt nach einem Klick)
function needClick(label, text, fn) {
  setStatus(text, "warn");
  return new Promise((resolve, reject) => {
    ui.click.replaceChildren(icon("hand-pointer"), label);
    ui.click.hidden = false;
    ui.click.onclick = async () => {
      ui.click.hidden = true;
      try {
        resolve(await fn());
      } catch (e) {
        reject(e);
      }
    };
  });
}

// ---------- Geräte-Leiste ----------
const isBoot = (p) => {
  const i = p?.getInfo?.() ?? {};
  return i.usbVendorId === BOOT_VID && (i.usbProductId & 0x8000) === 0;
};
async function pickPort() {
  const port = await navigator.serial.requestPort();
  const i = port.getInfo?.() ?? {};
  dev = { port, vid: i.usbVendorId, pid: i.usbProductId };
  renderBar();
  return port;
}
// nach einem Neustart meldet sich das Gerät neu an: gleichen Anschluss wieder nehmen, sonst neu wählen
async function devicePort() {
  if (!dev) return pickPort();
  const ports = await navigator.serial.getPorts();
  if (ports.includes(dev.port)) return dev.port;
  const same = ports.find((p) => {
    const i = p.getInfo?.() ?? {};
    return i.usbVendorId === dev.vid && i.usbProductId === dev.pid;
  });
  return same ? (dev.port = same) : pickPort();
}
function renderBar() {
  const v = (k) => lastInfo.flatMap(([, r]) => r).find(([n]) => n === k)?.[1];
  const sum = [v("Firmware")].filter(Boolean).join(" · ");
  ui.bar0.replaceChildren(
    deviceBar({
      connected: !!dev,
      busy: false,
      status: dev ? "verbunden (USB)" + (sum ? " · " + sum : "") : "nicht verbunden",
      kinds: ["serial"],
      connect: async () => {
        try {
          await pickPort();
          readDevice();
        } catch (e) {
          if (e?.name !== "NotFoundError") setStatus("Fehler: " + fehlerText(e), "bad");
        }
      },
      disconnect: () => {
        if (busy) return;
        dev = null;
        lastInfo = [];
        ui.info.replaceChildren();
        setStatus("");
        renderBar();
      },
      onError: (t) => setStatus(t, "bad"),
      hint: "GAT562 einschalten, per USB-C anschließen und „USB“ klicken, oder gleich „Installieren / Aktualisieren“.",
      panelTitle: "Mit dem Gerät",
      panel: [ui.btn, ui.read, ui.backup, ui.restore],
      panelOffline: true,
      panelOpen,
      onPanel: (o) => {
        panelOpen = o;
        renderBar();
      },
    }),
  );
  setBusy(busy);
}

// ---------- Meshtastic-Verbindung (zum Auslesen und für den Laufwerk-Modus) ----------
async function meshOpen(port, ms = 15000) {
  if (isBoot(port)) throw deFehler("Das Gerät ist gerade im Update-Modus. Erst „Installieren / Aktualisieren“ ausführen.");
  await closePort(port);
  const transport = await TransportSerial.createFromPort(port, 115200);
  const device = new MeshDevice(transport);
  const info = { metadata: null, myNodeNum: null, nodes: new Map() };
  let ready;
  const configured = new Promise((r) => (ready = r));
  device.events.onDeviceStatus.subscribe((s) => s === 7 && ready());
  device.events.onMyNodeInfo.subscribe((i) => (info.myNodeNum = i.myNodeNum));
  device.events.onDeviceMetadataPacket.subscribe((m) => (info.metadata = m.data));
  device.events.onNodeInfoPacket.subscribe((n) => info.nodes.set(n.num, n));
  const conn = { device, transport, port, info };
  try {
    device.configure().catch(() => {});
    const ok = await Promise.race([configured.then(() => true), sleep(ms).then(() => false)]);
    if (!ok) throw deFehler("Das Gerät antwortet nicht. Läuft darauf Meshtastic oder ThinkKira? Mit anderer Firmware (z. B. MeshCore) geht nur „Installieren / Aktualisieren“.");
  } catch (e) {
    await meshClose(conn);
    throw e;
  }
  return conn;
}
// ThinkKira-Version der laufenden Firmware („get“ → „m|funk|version“), null = kein ThinkKira
async function kiraVersion(device) {
  let da;
  const antwort = new Promise((r) => (da = r));
  device.events.onMeshPacket.subscribe((p) => {
    const v = p?.payloadVariant?.case === "decoded" ? p.payloadVariant.value : null;
    const f = v?.portnum === KIRA_PORT ? new TextDecoder().decode(v.payload).split("|") : [];
    if (f[0] === "m" && f[2]) da(f[2]);
  });
  device.sendPacket(new TextEncoder().encode("get"), KIRA_PORT, "self", 0, false, false).catch(() => {}); // Kira-Befehle bekommen kein ACK
  return Promise.race([antwort, sleep(3000).then(() => null)]);
}
async function meshClose(conn) {
  if (!conn) return;
  try {
    conn.device?.complete?.();
  } catch {}
  try {
    await within(conn.device?.transport?.toDevice?.close());
  } catch {}
  try {
    await within(conn.transport?.disconnect());
  } catch {}
  await closePort(conn.port);
}

function meshSections(c) {
  const me = c.info.nodes.get(c.info.myNodeNum);
  const md = c.info.metadata;
  const hw = md?.hwModel ?? me?.user?.hwModel;
  const hwName = hw === undefined ? "unbekannt" : (Protobuf.Mesh.HardwareModel?.[hw] ?? hw);
  return [
    [
      "Gerät",
      [
        ["Name", me?.user?.longName || "–"],
        ["Kurzname", me?.user?.shortName || "–"],
        ["Knoten-Nr.", c.info.myNodeNum ? "!" + c.info.myNodeNum.toString(16).padStart(8, "0") : "–"],
        ["Hardware", hwName],
      ],
    ],
    [
      "Firmware",
      [
        ["Firmware", c.info.kira ? "ThinkKira " + c.info.kira : md?.firmwareVersion ? "Meshtastic " + md.firmwareVersion : "unbekannt"],
        ["Bekannte Knoten", c.info.nodes.size],
        ["USB-Kennung", usbId()],
      ],
    ],
  ];
}
const usbId = () => (dev ? (dev.vid ?? 0).toString(16).padStart(4, "0") + ":" + (dev.pid ?? 0).toString(16).padStart(4, "0") : "–");

// ---------- Sprache am Gerät ----------
// Admin-Nachricht store_ui_config (Feld 46) mit version 7777 = „nur Sprache“ (ThinkKira-Firmware ab 0.1.4)
const LANG = { de: 2, en: 0 };
const langValue = () => ui.lang?.value || "de";
function langPacket(code) {
  const inner = [0x08, 0xe1, 0x3c, 0x58, LANG[code] ?? 2];
  return new Uint8Array([0xf2, 0x02, inner.length, ...inner]);
}
async function sendLang(port, code) {
  const c = await meshOpen(port);
  try {
    await c.device.sendPacket(langPacket(code), Protobuf.Portnums.PortNum.ADMIN_APP, "self").catch(() => {});
    await sleep(800);
  } finally {
    await meshClose(c);
  }
}
// nach dem Aufspielen: warten, bis die Firmware wieder per USB da ist, dann Sprache setzen
async function setLangAfterInstall() {
  const code = langValue();
  setStatus("Warte auf den Neustart, dann Sprache einstellen …");
  const t0 = Date.now();
  let port = null;
  while (!port && Date.now() - t0 < 25000) {
    await sleep(1000);
    const ports = await navigator.serial.getPorts();
    port = ports.find((p) => {
      const i = p.getInfo?.() ?? {};
      return !isBoot(p) && (dev ? i.usbVendorId === dev.vid && i.usbProductId === dev.pid : i.usbVendorId === BOOT_VID);
    });
  }
  if (!port) return false;
  await sleep(3000); // Firmware fertig starten lassen
  try {
    await sendLang(port, code);
    dev.port = port;
    return true;
  } catch {
    return false;
  }
}
function applyLang() {
  run(async () => {
    try {
      localStorage.setItem("tk-gat-lang", langValue());
    } catch {}
    const port = await devicePort();
    setStatus("Sprache am Gerät wird eingestellt …");
    await sendLang(port, langValue());
    setProgress(100, true);
    setStatus("Sprache eingestellt: " + (langValue() === "de" ? "Deutsch" : "English") + ".", "ok");
  });
}

// ---------- Laufwerk (UF2) ----------
// Gerät per Meshtastic-Befehl als Laufwerk öffnen, dann das Laufwerk wählen lassen
async function openDrive(text) {
  const port = await devicePort();
  if (!isBoot(port)) {
    setStatus("Gerät wird als USB-Laufwerk geöffnet …");
    const c = await meshOpen(port);
    try {
      await c.device.enterDfuMode();
    } catch {}
    await sleep(500);
    await meshClose(c);
    await sleep(3000);
  }
  return needClick("Laufwerk wählen", text + " Ein Laufwerk (z. B. „GAT562“ oder „RAK4631“) ist erschienen: auf „Laufwerk wählen“ klicken und das Laufwerk selbst wählen.", pickDrive);
}
async function pickDrive() {
  const dir = await window.showDirectoryPicker({ id: "tk-gat-uf2", mode: "readwrite", startIn: "desktop" });
  let info = "";
  try {
    info = await (await (await dir.getFileHandle("INFO_UF2.TXT")).getFile()).text();
  } catch {
    throw deFehler("Im gewählten Ordner fehlt INFO_UF2.TXT. Bitte das Laufwerk des Geräts wählen.");
  }
  if (!/nRF52840/i.test(info)) throw deFehler("Das Laufwerk gehört nicht zu einem nRF52840-Gerät (siehe INFO_UF2.TXT).");
  return dir;
}
// UF2 blockweise schreiben. Am Ende startet das Gerät neu, das Laufwerk verschwindet: Fehler beim Schließen ist normal.
async function writeUf2(dir, name, data, from, to) {
  const w = await (await dir.getFileHandle(name, { create: true })).createWritable({ keepExistingData: false });
  const CH = 64 * 1024;
  let written = 0;
  try {
    for (let o = 0; o < data.length; o += CH) {
      await w.write(data.subarray(o, Math.min(o + CH, data.length)));
      written = Math.min(o + CH, data.length);
      setProgress(Math.round(from + ((to - from) * written) / data.length));
    }
    await w.close();
  } catch (e) {
    if (written < data.length * 0.98) throw e;
  }
}

// ---------- Firmware-Auswahl ----------
const tagOf = (src) => (src.startsWith("tk:v") ? src.slice(3) : "");
const assetUrl = (name, tag = "", dl = false) => {
  const q = new URLSearchParams({ asset: name });
  if (tag) q.set("tag", tag);
  if (dl) q.set("download", "1");
  return fw + "?" + q;
};
async function fetchBytes(url) {
  const r = await fetch(url, { cache: "no-store" });
  if (!r.ok) throw deFehler("Download fehlgeschlagen (" + r.status + ")");
  return new Uint8Array(await r.arrayBuffer());
}
async function loadManifest() {
  try {
    const r = await fetch(assetUrl("manifest.json"), { cache: "no-store" });
    if (!r.ok) throw new Error(r.status);
    manifest = await r.json();
    ui.version.textContent = manifest.version;
  } catch {
    manifest = null;
    ui.version.textContent = "nicht erreichbar";
    setStatus("Das neueste Release konnte nicht geladen werden. Bitte später noch mal versuchen.", "bad");
  }
  const rel = await fetch(fw + "?releases=1").then((r) => (r.ok ? r.json() : [])).catch(() => []);
  const opts = [el("option", { value: "tk:latest" }, "ThinkKira GAT " + (manifest?.version ?? "") + " (neueste, empfohlen)")];
  const old = (Array.isArray(rel) ? rel : []).filter((r) => r.tag.slice(1) !== manifest?.version);
  if (old.length) opts.push(el("optgroup", { label: "Ältere Versionen" }, ...old.map((r) => el("option", { value: "tk:" + r.tag }, "ThinkKira GAT " + r.tag.slice(1) + (r.date ? " vom " + r.date.split("-").reverse().join(".") : "")))));
  opts.push(el("option", { value: "file" }, "Eigene Firmware-Datei (.zip oder .uf2) vom PC …"));
  ui.src.replaceChildren(...opts);
  sourceChanged();
}
// „Gerät vorher komplett löschen“: nur angehakt, wenn die gewählte Version es verlangt
let eraseSeq = 0;
async function eraseCheck(v) {
  const seq = ++eraseSeq;
  let need = false;
  if (v === "tk:latest") need = !!manifest?.erase_required;
  else if (v.startsWith("tk:"))
    need = await fetch(assetUrl("manifest.json", tagOf(v)), { cache: "no-store" })
      .then((r) => (r.ok ? r.json() : null))
      .then((m) => !!m?.erase_required)
      .catch(() => false);
  if (seq !== eraseSeq) return;
  ui.erase.checked = need;
  ui.eraseHint.textContent = need ? "Diese Version verlangt ein komplettes Löschen. Vorher „Backup erstellen“ empfohlen." : "";
  ui.eraseHint.hidden = !need;
}
function sourceChanged() {
  const v = ui.src.value;
  eraseCheck(v);
  ui.ownBox.hidden = v !== "file";
  ui.srcHint.textContent =
    v === "file"
      ? "Erlaubt sind DFU-Pakete (*.zip, werden per Kabel ohne Knopf aufgespielt) und UF2-Dateien (*.uf2, über das Laufwerk). Nur Dateien für das GAT562 / nRF52840 verwenden!"
      : v !== "tk:latest"
        ? "Ältere Version: nur nötig, wenn die neueste Probleme macht."
        : "";
  setBusy(busy);
}

// ---------- Aktionen ----------
async function run(task) {
  if (busy) return;
  setBusy(true);
  setProgress(0);
  ui.click.hidden = true;
  try {
    await task();
  } catch (e) {
    console.error(e);
    setProgress(0);
    ui.click.hidden = true;
    if (e?.name === "AbortError") setStatus("Abgebrochen.");
    else setStatus("Fehler: " + fehlerText(e), "bad");
  } finally {
    setBusy(false);
  }
}

// Ohne Knopf: Bootloader per 1200-Baud-Touch, dann DFU-Paket senden
async function dfuInstall(pkg) {
  let port = await devicePort();
  if (!isBoot(port)) {
    setStatus("Gerät wechselt in den Update-Modus …");
    await closePort(port);
    await touch1200(port);
    await sleep(1500);
    port = await waitBootPort(8000);
    if (!port) port = await needClick("Update-Anschluss wählen", "Noch ein Klick nötig: auf „Update-Anschluss wählen“ klicken und das Gerät erneut wählen.", () => navigator.serial.requestPort({ filters: [{ usbVendorId: BOOT_VID }] }));
  }
  setStatus("Firmware wird aufgespielt … Kabel nicht abziehen.");
  await flashDfu(port, pkg, (p) => setProgress(Math.max(1, p)));
}

function install() {
  const src = ui.src.value;
  const own = ui.own.files?.[0];
  run(async () => {
    if (!dev) await pickPort(); // gleich hier, solange der Klick noch frisch ist
    const tag = tagOf(src);
    const name = src === "file" ? "„" + own?.name + "“" : "ThinkKira GAT " + (tag ? tag.slice(1) : manifest.version);
    const ownData = src === "file" ? new Uint8Array(await own.arrayBuffer()) : null;
    const ownUf2 = ownData && /\.uf2$/i.test(own.name);
    if (ui.erase.checked || ownUf2) {
      // Laufwerk-Weg: (löschen,) dann UF2 schreiben
      setStatus("Firmware wird geladen …");
      const data = ownUf2 ? ownData : await fetchBytes(assetUrl(UF2, tag));
      if (ownData && !ownUf2) throw deFehler("Zum Löschen bitte eine .uf2-Datei wählen oder „komplett löschen“ abhaken.");
      let from = 1;
      if (ui.erase.checked) {
        const er = await fetchBytes(assetUrl(ERASE));
        const dir = await openDrive("Schritt 1 von 2: löschen.");
        setStatus("Gerät wird komplett gelöscht …");
        await writeUf2(dir, "ERASE.UF2", er, 1, 30);
        await sleep(4000);
        from = 30;
      }
      const dir = ui.erase.checked
        ? await needClick("Laufwerk wählen", "Gelöscht. Sobald das Laufwerk wieder da ist: auf „Laufwerk wählen“ klicken und es erneut wählen (Schritt 2 von 2).", pickDrive)
        : await openDrive("");
      setStatus("Firmware wird aufgespielt …");
      await writeUf2(dir, "FIRMWARE.UF2", data, from, 100);
    } else {
      setStatus("Firmware wird geladen …");
      const zip = ownData ?? (await fetchBytes(assetUrl(OTA, tag)));
      await dfuInstall(await readDfuZip(zip.buffer));
    }
    setProgress(100, true);
    lastInfo = [];
    ui.info.replaceChildren();
    if (src === "file") return setStatus("Fertig! " + name + " ist installiert. Das Gerät startet neu.", "ok");
    const langOk = await setLangAfterInstall();
    // Firmware nicht zurück, aber der Update-Anschluss noch da: das Gerät hat die neue Firmware nicht übernommen
    if (!langOk && (await navigator.serial.getPorts()).some(isBoot))
      return setStatus(
        "Das Gerät hat die neue Firmware nicht übernommen und steht noch im Update-Modus (Anzeige „DFU“). Bitte gleich nochmal „Installieren / Aktualisieren“ klicken. Klappt es wieder nicht: unten die Datei „UF2“ herunterladen und aufs Laufwerk des Geräts ziehen.",
        "bad",
      );
    setStatus(
      "Fertig! " + name + " ist installiert." + (langOk ? " Sprache: " + (langValue() === "de" ? "Deutsch" : "English") + "." : " Sprache bitte mit „Sprache einstellen“ setzen (Standard: Deutsch)."),
      "ok",
    );
  });
}

function readDevice() {
  run(async () => {
    const port = await devicePort();
    if (isBoot(port)) {
      showInfo([["Gerät", [["Zustand", "Update-Modus (Bootloader)"], ["USB-Kennung", usbId()]]]]);
      setStatus("Das Gerät ist im Update-Modus. Mit „Installieren / Aktualisieren“ geht es weiter.", "ok");
      return;
    }
    setStatus("Lese Name, Hardware und Firmware …");
    setProgress(30);
    const c = await meshOpen(port);
    try {
      c.info.kira = await kiraVersion(c.device);
      showInfo(meshSections(c));
    } finally {
      await meshClose(c);
    }
    setProgress(100, true);
    setStatus("Gerät ausgelesen. Nichts wurde verändert.", "ok");
  });
}

// Backup = CURRENT.UF2 vom Laufwerk (Firmware-Abbild). Danach wird es sofort zurückgeschrieben, damit das Gerät
// das Laufwerk verlässt und normal startet (ohne Reset-Knopf geht es sonst nicht).
function backup() {
  run(async () => {
    if (!dev) await pickPort();
    const dir = await openDrive("Backup:");
    setStatus("Backup wird gelesen …");
    setProgress(10);
    const data = new Uint8Array(await (await (await dir.getFileHandle("CURRENT.UF2")).getFile()).arrayBuffer());
    if (data.length < 512 || data.length % 512) throw deFehler("CURRENT.UF2 ist unvollständig.");
    download(data, "thinkkira-gat-backup-" + new Date().toISOString().slice(0, 16).replace(/[:T]/g, "-") + ".uf2");
    setStatus("Backup gespeichert. Gerät wird neu gestartet (Abbild wird zurückgeschrieben) …");
    await writeUf2(dir, "FIRMWARE.UF2", data, 40, 100);
    setProgress(100, true);
    setStatus("Backup gespeichert (.uf2). Das Gerät startet neu.", "ok");
  });
}
function restoreFile() {
  const f = ui.file.files?.[0];
  if (!f) return;
  run(async () => {
    if (!/\.uf2$/i.test(f.name)) throw deFehler("Bitte eine .uf2-Datei wählen (z. B. ein Backup von hier).");
    const data = new Uint8Array(await f.arrayBuffer());
    const dir = await openDrive("Zurückspielen:");
    setStatus("Backup wird zurückgespielt …");
    await writeUf2(dir, "FIRMWARE.UF2", data, 1, 100);
    setProgress(100, true);
    setStatus("Backup „" + f.name + "“ wurde zurückgespielt. Das Gerät startet neu.", "ok");
  });
}
// Datei-Dialog öffnen: vorher den Anschluss wählen lassen (beides braucht einen frischen Klick)
async function restoreClick() {
  if (busy) return;
  try {
    if (!dev) await pickPort();
  } catch (e) {
    if (e?.name !== "NotFoundError") setStatus("Fehler: " + fehlerText(e), "bad");
    return;
  }
  ui.file.value = "";
  ui.file.click();
}

// ---------- Aufbau ----------
function mount() {
  root = document.getElementById("tk-gat-loader");
  if (!root || root.dataset.tkStarted) return;
  root.dataset.tkStarted = "1";
  fw = new URL(root.dataset.firmware || "firmware.php", location.href).href;
  root.classList.add("tk-loader");
  ui.version = el("strong", {}, "wird geladen …");
  ui.erase = el("input", { type: "checkbox", id: "tk-gat-erase", class: "form-check-input" });
  ui.erase.checked = false;
  ui.eraseHint = el("div", { class: "form-text mt-0 text-danger" });
  ui.eraseHint.hidden = true;
  const b = (cls, onclick, ic, text) => el("button", { type: "button", class: "btn btn-sm " + cls + " me-2 mt-2", onclick }, icon(ic), text);
  ui.btn = b("btn-primary", install, "download", "Installieren / Aktualisieren");
  ui.read = b("btn-outline-secondary", readDevice, "info-circle", "Gerät auslesen");
  ui.backup = b("btn-outline-secondary", backup, "save", "Backup erstellen");
  ui.restore = b("btn-outline-secondary", restoreClick, "upload", "Backup zurückspielen");
  ui.file = el("input", { type: "file", accept: ".uf2", class: "d-none", onchange: restoreFile });
  ui.src = el("select", { id: "tk-gat-src", class: "form-select", onchange: sourceChanged }, el("option", { value: "tk:latest" }, "ThinkKira GAT (neueste, empfohlen)"));
  ui.own = el("input", { type: "file", accept: ".zip,.uf2", class: "form-control", "aria-label": "Firmware-Datei", onchange: () => setBusy(busy) });
  ui.ownBox = el("div", { class: "mt-2" }, ui.own);
  ui.lang = el("select", { id: "tk-gat-lang", class: "form-select w-auto d-inline-block me-2" }, el("option", { value: "de" }, "Deutsch"), el("option", { value: "en" }, "English"));
  try {
    ui.lang.value = localStorage.getItem("tk-gat-lang") || "de";
  } catch {}
  ui.lang.addEventListener("change", () => {
    try {
      localStorage.setItem("tk-gat-lang", ui.lang.value);
    } catch {}
  });
  ui.langBtn = el("button", { type: "button", class: "btn btn-outline-secondary", onclick: applyLang }, icon("language"), "Sprache einstellen");
  ui.ownBox.hidden = true;
  ui.srcHint = el("div", { class: "form-text mb-2" });
  ui.click = el("button", { type: "button", class: "btn btn-warning mt-3" });
  ui.click.hidden = true;
  ui.status = el("p", { class: "mt-3 mb-0 text-muted", role: "status" });
  ui.pbar = el("div", { class: "progress-bar", style: { width: "0%" } });
  ui.progress = el("div", { class: "progress mt-3", role: "progressbar", style: { height: "1.4rem" } }, ui.pbar);
  ui.progress.hidden = true;
  ui.info = el("div");
  ui.bar0 = el("div");
  // Im ThinkKira-Programm (App-Stil): Anleitung und lange Hinweise eingeklappt
  const inApp = !!window.ThinkKiraHost;
  const hilfe = (...k) => (inApp ? el("details", { class: "tk-hilfe mb-3" }, el("summary", {}, icon("info-circle"), " Anleitung und Hinweise"), ...k.filter(Boolean)) : k);
  const dl = (name, text) => el("a", { href: "#", onclick: (e) => (e.preventDefault(), (location.href = assetUrl(name, tagOf(ui.src.value), true))) }, text);
  root.replaceChildren(
    ...[
      ui.bar0,
      !canSerial ? el("div", { class: "alert alert-warning" }, icon("exclamation-triangle"), "Dieser Browser kann keine USB-Geräte ansprechen. Bitte Chrome oder Edge am PC nutzen.") : null,
      el("p", { class: "text-muted" }, "aktuelle Version ", ui.version, " · ", el("a", { href: "https://github.com/Kirakodo/ThinkKiraGAT/releases/latest", target: "_blank", rel: "noopener" }, "GitHub")),
      hilfe(el(
        "ol",
        { class: "tk-steps" },
        el("li", {}, el("strong", {}, "Zuerst die LoRa-Antenne anschrauben."), " Nie ohne Antenne senden."),
        el("li", {}, "Chrome oder Edge am PC verwenden, Gerät einschalten und per USB-C anschließen."),
        el("li", {}, "Firmware wählen (normalerweise die neueste), dann „Installieren / Aktualisieren“ klicken und das Gerät wählen."),
        el("li", {}, "Das Gerät springt selbst in den Update-Modus, kein Knopf nötig. Fragt Chrome noch einmal, den gelben Knopf klicken und das Gerät erneut wählen."),
      ), inApp && gatHinweise()),
      el("label", { class: "form-label", for: "tk-gat-src" }, "Firmware"),
      ui.src,
      ui.ownBox,
      ui.srcHint,
      el("label", { class: "form-label", for: "tk-gat-lang" }, "Sprache am Gerät / Device language"),
      el("div", { class: "mb-1" }, ui.lang, ui.langBtn),
      el("div", { class: "form-text mb-3" }, "Wird nach dem Installieren automatisch eingestellt. „Sprache einstellen“ ändert sie sofort, ohne neu zu installieren."),
      el("div", { class: "form-check mb-3" }, ui.erase, el("label", { class: "form-check-label", for: "tk-gat-erase" }, "Gerät vorher komplett löschen (löscht alle Einstellungen, Knoten und Nachrichten)"), ui.eraseHint),
      inApp ? null : gatHinweise(),
      ui.file,
      ui.click,
      ui.progress,
      ui.status,
      ui.info,
    ].flat().filter(Boolean),
  );
  function gatHinweise() { return [el(
        "p",
        { class: "form-text mb-0" },
        "„Gerät auslesen“ zeigt Name, Hardware und Firmware, ohne etwas zu ändern. „Backup erstellen“ speichert das Firmware-Abbild des Geräts (CURRENT.UF2) als .uf2-Datei, „Backup zurückspielen“ stellt es wieder her. Löschen, Backup und Zurückspielen öffnen das Gerät als USB-Laufwerk; das klappt mit Meshtastic oder ThinkKira auf dem Gerät.",
      ),
      el("p", { class: "form-text" }, "Ohne PC: Update per Bluetooth mit der App „nRF Device Firmware Update“ und dem ", dl(OTA, "DFU-Paket (.zip)"), ". Dateien zum Herunterladen: ", dl(UF2, "UF2"), " · ", dl(ERASE, "Lösch-Datei"), ".")]; }
  renderBar();
  loadManifest();
}

if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", mount);
else mount();
