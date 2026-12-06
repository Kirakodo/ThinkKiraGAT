// ThinkKira GAT Loader – Firmware fürs GAT562 30S T9 aus dem neuesten GitHub-Release aufspielen.
// Das Gerät hat kein WLAN. Weg 1: USB (UF2-Laufwerk, Chrome/Edge können die Datei direkt draufschreiben),
// Weg 2: Bluetooth (DFU-ZIP mit der App „nRF Device Firmware Update“). Komplett auf Deutsch.
// Einbettung: <div id="tk-gat-loader" data-firmware="/pfad/zu/firmware.php"></div> + dieses Modul + CSS.
// SPDX-License-Identifier: GPL-3.0-only
import "./loader.css";
import { el, icon, download } from "./ui.js";

let root, fw, manifest = null, releases = [];
let busy = false;
const ui = {};
const canWrite = typeof window !== "undefined" && "showDirectoryPicker" in window;

function setStatus(text, kind = "") {
  const cls = { ok: "alert alert-success", bad: "alert alert-danger", warn: "alert alert-warning" }[kind] || "text-muted";
  ui.status.className = "mt-3 mb-0 " + cls;
  ui.status.textContent = text;
}
function setProgress(pct, done = false) {
  ui.progress.classList.toggle("d-none", pct <= 0);
  ui.bar.className = done ? "progress-bar bg-success" : "progress-bar progress-bar-striped progress-bar-animated";
  ui.bar.style.width = pct + "%";
  ui.bar.textContent = pct + " %";
}
function setBusy(b) {
  busy = b;
  ui.flash.disabled = b || !canWrite || !manifest;
  for (const x of ui.dl) x.disabled = b || !manifest;
}

// ausgewählte Version: "" = neueste
const tag = () => ui.ver?.value || "";
const assetUrl = (name, dl = false) => {
  const q = new URLSearchParams({ asset: name });
  if (tag() && ["thinkkira-gat.uf2", "thinkkira-gat-ota.zip", "manifest.json"].includes(name)) q.set("tag", tag());
  if (dl) q.set("download", "1");
  return fw + "?" + q;
};

async function loadManifest() {
  try {
    const r = await fetch(assetUrl("manifest.json"), { cache: "no-store" });
    if (!r.ok) throw new Error(r.status);
    manifest = await r.json();
    ui.version.textContent = manifest.version;
    if (manifest.release_url) ui.gh.href = manifest.release_url;
    ui.erase.checked = !!manifest.erase_required;
    ui.eraseHint.classList.toggle("d-none", !manifest.erase_required);
    setStatus(canWrite ? "Bereit." : "Dieser Browser kann nicht direkt aufs Gerät schreiben. Nimm Chrome oder Edge am PC, oder lade die Datei herunter und ziehe sie selbst aufs Laufwerk.", canWrite ? "" : "warn");
  } catch {
    manifest = null;
    ui.version.textContent = "nicht erreichbar";
    setStatus("Das Release konnte nicht geladen werden. Bitte später noch mal versuchen.", "bad");
  }
  setBusy(busy);
}
async function loadReleases() {
  try {
    const r = await fetch(fw + "?releases=1", { cache: "no-store" });
    const j = await r.json();
    releases = Array.isArray(j) ? j : [];
  } catch {
    releases = [];
  }
  ui.ver.replaceChildren(
    el("option", { value: "" }, "Neueste Version"),
    ...releases.slice(1).map((x) => el("option", { value: x.tag }, `${x.tag.slice(1)} (${x.date.split("-").reverse().join(".")})`)),
  );
}

async function fetchBytes(name) {
  const r = await fetch(assetUrl(name), { cache: "no-store" });
  if (!r.ok) throw new Error(`Download ${name}: HTTP ${r.status}`);
  return new Uint8Array(await r.arrayBuffer());
}

// UF2-Datei blockweise aufs Laufwerk schreiben. Der Bootloader nimmt die Blöcke beim Schreiben an und startet
// am Ende neu: dann verschwindet das Laufwerk und das Schließen der Datei schlägt oft fehl. Das ist normal.
async function writeUf2(dir, name, data, from, to) {
  const fh = await dir.getFileHandle(name, { create: true });
  const w = await fh.createWritable({ keepExistingData: false });
  const CH = 64 * 1024;
  let written = 0;
  try {
    for (let o = 0; o < data.length; o += CH) {
      await w.write(data.subarray(o, Math.min(o + CH, data.length)));
      written = Math.min(o + CH, data.length);
      setProgress(Math.round(from + ((to - from) * written) / data.length));
    }
    await w.close();
    return { ok: true, early: false };
  } catch (e) {
    // fast alles geschrieben und Laufwerk weg = Gerät startet neu
    if (written >= data.length * 0.98) return { ok: true, early: true };
    throw e;
  }
}

async function pickDrive(text) {
  setStatus(text);
  const dir = await window.showDirectoryPicker({ id: "tk-gat-uf2", mode: "readwrite", startIn: "desktop" });
  let info = "";
  try {
    info = await (await (await dir.getFileHandle("INFO_UF2.TXT")).getFile()).text();
  } catch {
    throw new Error("Im gewählten Ordner fehlt INFO_UF2.TXT. Bitte das Laufwerk des Geräts wählen (erscheint nach 2× Reset).");
  }
  ui.info.replaceChildren(el("pre", { class: "small bg-light border rounded p-2 mt-3 mb-0" }, info.trim()));
  if (!/nRF52840/i.test(info)) throw new Error("Das Laufwerk gehört nicht zu einem nRF52840-Gerät (siehe INFO_UF2.TXT).");
  return dir;
}

async function flash() {
  if (busy || !manifest) return;
  setBusy(true);
  setProgress(0);
  ui.info.replaceChildren();
  try {
    const fwData = await fetchBytes("thinkkira-gat.uf2");
    if (ui.erase.checked) {
      const er = await fetchBytes("thinkkira-gat-erase.uf2");
      let dir = await pickDrive("Laufwerk des Geräts wählen (Schritt 1 von 2: löschen) …");
      setStatus("Gerät wird komplett gelöscht …");
      await writeUf2(dir, "ERASE.UF2", er, 1, 30);
      setStatus("Gelöscht. Warte, bis das Laufwerk wieder da ist (bei Bedarf noch mal 2× Reset drücken), dann das Laufwerk erneut wählen.", "warn");
      await new Promise((r) => setTimeout(r, 4000));
      dir = await pickDrive("Laufwerk erneut wählen (Schritt 2 von 2: Firmware) …");
      setStatus("Firmware wird aufgespielt …");
      await writeUf2(dir, "FIRMWARE.UF2", fwData, 30, 100);
    } else {
      const dir = await pickDrive("Laufwerk des Geräts wählen …");
      setStatus("Firmware wird aufgespielt …");
      await writeUf2(dir, "FIRMWARE.UF2", fwData, 1, 100);
    }
    setProgress(100, true);
    setStatus(`Fertig. ThinkKira ${manifest.version} ist drauf, das Gerät startet neu. Bei Problemen: einmal Reset drücken.`, "ok");
  } catch (e) {
    setProgress(0);
    if (e?.name === "AbortError") setStatus("Abgebrochen.");
    else setStatus("Fehler: " + (e?.message || e), "bad");
  } finally {
    setBusy(false);
  }
}

function render() {
  ui.version = el("strong", {}, "…");
  ui.gh = el("a", { href: "https://github.com/Kirakodo/ThinkKiraGAT/releases", target: "_blank", rel: "noopener" }, "Änderungen");
  ui.ver = el("select", { class: "form-select form-select-sm w-auto d-inline-block ms-2", onchange: loadManifest }, el("option", { value: "" }, "Neueste Version"));
  ui.erase = el("input", { class: "form-check-input", type: "checkbox", id: "tk-gat-erase" });
  ui.eraseHint = el("div", { class: "form-text text-danger d-none" }, "Diese Version braucht ein gelöschtes Gerät. Einstellungen und Knoten gehen verloren.");
  ui.flash = el("button", { type: "button", class: "btn btn-primary", onclick: flash }, icon("microchip"), "Laufwerk wählen und Firmware aufspielen");
  ui.bar = el("div", { class: "progress-bar", role: "progressbar", style: { width: "0%" } });
  ui.progress = el("div", { class: "progress mt-3 d-none", style: { height: "1.4rem" } }, ui.bar);
  ui.status = el("p", { class: "mt-3 mb-0 text-muted" }, "Lade Release …");
  ui.info = el("div");
  const dlBtn = (name, label, ic) => el("button", { type: "button", class: "btn btn-outline-secondary btn-sm me-2 mb-2", onclick: () => (location.href = assetUrl(name, true)) }, icon(ic), label);
  ui.dl = [dlBtn("thinkkira-gat.uf2", "Firmware (UF2, USB)", "download"), dlBtn("thinkkira-gat-ota.zip", "Firmware (ZIP, Bluetooth)", "download"), dlBtn("thinkkira-gat-erase.uf2", "Lösch-Datei (UF2)", "eraser")];

  root.replaceChildren(
    el(
      "div",
      { class: "tk-gat-loader" },
      el("p", {}, "Firmware für das ", el("strong", {}, "GAT562 30S T9"), " (ThinkKira). Version: ", ui.version, " · ", ui.gh, ui.ver),
      el(
        "fieldset",
        { class: "border rounded p-3 mb-3" },
        el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, icon("usb", "fab fa-usb me-1"), "Per USB (empfohlen)"),
        el(
          "ol",
          { class: "tk-steps mb-3" },
          el("li", {}, "Antenne dranlassen. Gerät per USB-C an den PC stecken."),
          el("li", {}, "Reset-Knopf im kleinen Loch neben der USB-Buchse ", el("strong", {}, "2× schnell"), " drücken. Ein Laufwerk erscheint (Name z. B. „RAK4631“ oder „GAT562“)."),
          el("li", {}, "Unten auf den Knopf klicken und das ", el("strong", {}, "Laufwerk selbst"), " wählen (nicht einen Ordner darin). Chrome fragt, ob es schreiben darf: „Änderungen speichern“ / „Zulassen“."),
          el("li", {}, "Fertig, wenn das Laufwerk verschwindet und das Gerät neu startet."),
        ),
        el("div", { class: "form-check mb-3" }, ui.erase, el("label", { class: "form-check-label", for: "tk-gat-erase" }, "Gerät vorher komplett löschen (Einstellungen, Knoten und Nachrichten gehen verloren)"), ui.eraseHint),
        ui.flash,
        ui.progress,
        ui.status,
        ui.info,
      ),
      el(
        "fieldset",
        { class: "border rounded p-3 mb-3" },
        el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, icon("bluetooth-b", "fab fa-bluetooth-b me-1"), "Per Bluetooth (Handy)"),
        el(
          "ol",
          { class: "tk-steps mb-3" },
          el("li", {}, "„Firmware (ZIP, Bluetooth)“ unten aufs Handy laden."),
          el("li", {}, "App „nRF Device Firmware Update“ (Nordic) öffnen, ZIP wählen, Gerät wählen, Start."),
          el("li", {}, "Nicht für die Erstinstallation: dafür USB nehmen."),
        ),
      ),
      el("fieldset", { class: "border rounded p-3" }, el("legend", { class: "float-none w-auto px-1 fs-6 fw-bold" }, icon("download"), "Dateien zum Herunterladen"), el("div", {}, ...ui.dl), el("div", { class: "form-text" }, "UF2-Datei kannst du auch selbst aufs Laufwerk ziehen (nach 2× Reset). Lösch-Datei zuerst, wenn das Gerät komplett geleert werden soll.")),
    ),
  );
  setBusy(false);
}

function start() {
  root = document.getElementById("tk-gat-loader");
  if (!root || root.dataset.tkStarted) return;
  root.dataset.tkStarted = "1";
  fw = root.dataset.firmware || "firmware.php";
  render();
  loadReleases();
  loadManifest();
}
if (document.readyState === "loading") document.addEventListener("DOMContentLoaded", start);
else start();
