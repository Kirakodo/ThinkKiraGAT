// ThinkKira – Seite „MQTT“: Server, was gesendet und was geholt wird, je Kanal an/aus.
// Datei ist in ThinkKiraM5, ThinkKiraSX und ThinkKiraGAT gleich. Bits wie in src/custom/…/KiraMqtt.h.
// SPDX-License-Identifier: GPL-3.0-only
import { Protobuf } from "@meshtastic/core";
import { create, clone } from "@bufbuild/protobuf";
import { el, group, renderMessage } from "./form.js";

const P = Protobuf;
const TX = { standort: 1, werte: 2, name: 4, text: 8, andere: 16 };
const RX = { text: 32, standort: 64, funk: 128, zeit: 256 };
const ALLES = 0x1ff;
const VORSCHLAG = TX.standort | TX.werte | TX.name | RX.standort | RX.zeit; // solange MQTT noch nie an war
const OEFFENTLICH = "mqtt.meshtastic.org";
const bytes = (s) => new TextEncoder().encode(s).length;
const wegTexte = {
  wlan: "Das Gerät verbindet sich selbst über sein WLAN.",
  programm: "Über das ThinkKira-Programm oder die App (USB oder Bluetooth). Das Gerät muss dort verbunden sein.",
};

// Antwort des Geräts: mq|maske|zustand (0 nicht verbunden, 1 direkt, 2 über Programm/App)
export const mqttAntwort = (teile) => ({ maske: +teile[0], zustand: +teile[1] });

export function mqttWert(state) {
  const m = state.moduleConfig.mqtt;
  if (!m) return "wird gelesen …";
  if (!m.enabled) return "Aus";
  return "An, " + mqttZustand(state);
}
// Läuft MQTT über das Programm, kennt nur dieses den echten Stand (Host.mqttStand). Das Gerät meldet dann immer 2.
const mqttZustand = (state) => window.ThinkKiraHost?.mqttStand?.() || ["nicht verbunden", "verbunden", "über Programm oder App"][state.mq?.zustand ?? 0] || "nicht verbunden";

// o: { state, weg: "wlan"|"programm", btn, grid, toast, withEdit, kiraSend, kiraSpeichern }
export function mqttSeite(o) {
  const { state } = o;
  const alt = state.moduleConfig.mqtt;
  if (!alt || !state.mq) return group("MQTT", el("div", { class: "text-muted small" }, "wird gelesen …"));
  // Zustand auffrischen, wenn die Seite neu gezeigt wird
  if (!(Date.now() - state.mqFrage < 10000)) {
    state.mqFrage = Date.now();
    setTimeout(() => o.kiraSend("mqtt"), 0);
  }
  const m = clone(P.ModuleConfig.ModuleConfig_MQTTConfigSchema, alt);
  let maske = !m.enabled && state.mq.maske === ALLES ? VORSCHLAG : state.mq.maske;

  let nr = 0;
  const schalter = (titel, an, fn, text) => {
    const id = "tk-mqtt-" + nr++;
    const i = el("input", { type: "checkbox", role: "switch", class: "form-check-input", id, "aria-label": titel, onchange: (e) => fn(e.target.checked) });
    i.checked = an;
    return el("div", { class: "form-check form-switch mb-2" }, i, el("label", { class: "form-check-label", for: id }, titel, text ? el("small", { class: "d-block text-muted" }, text) : null));
  };
  const bit = (titel, b, text) => schalter(titel, !!(maske & b), (an) => (maske = an ? maske | b : maske & ~b), text);
  const feld = (titel, name, max, x = {}) => {
    const id = "tk-mqtt-" + name;
    const i = el("input", { type: "text", class: "form-control form-control-sm", id, value: m[name] ?? "", autocomplete: "off", spellcheck: "false", ...x });
    i.addEventListener("input", () => {
      m[name] = name === "password" ? i.value : i.value.trim();
      i.classList.toggle("is-invalid", bytes(m[name]) > max);
    });
    return el("div", { class: "mb-2" }, el("label", { class: "form-label small mb-1", for: id }, titel), i, el("div", { class: "invalid-feedback" }, `Höchstens ${max} Zeichen.`));
  };

  const stand = alt.enabled ? mqttZustand(state) : "aus";
  const wlanFehlt = o.weg === "wlan" && !state.config.network?.wifiEnabled;
  const server = group(
    "Server",
    schalter("MQTT einschalten", m.enabled, (an) => (m.enabled = an), "Status: " + stand),
    wlanFehlt ? el("div", { class: "alert alert-warning small py-2 mb-2" }, "WLAN ist aus. MQTT geht erst, wenn du WLAN einschaltest.") : null,
    o.weg === "programm" && !window.ThinkKiraHost?.mqttStand
      ? el("div", { class: "alert alert-warning small py-2 mb-2" }, "Dieses Gerät hat kein WLAN. MQTT braucht das ThinkKira-Programm oder die App in einer Version, die MQTT weiterleitet.")
      : null,
    feld("Adresse", "address", 63, { placeholder: "mqtt.example.com:8883", inputmode: "url", autocapitalize: "off" }),
    el("div", { class: "form-text mb-2" }, `Leer oder ${OEFFENTLICH}: öffentlicher Server. Dort können Fremde mitlesen.`),
    feld("Benutzer", "username", 63, { placeholder: "leer = ohne Anmeldung", autocapitalize: "off" }),
    feld("Passwort", "password", 31, { type: "password", autocomplete: "new-password" }),
    schalter("Verschlüsselte Verbindung (TLS)", m.tlsEnabled, (an) => (m.tlsEnabled = an), "Meist Port 8883, ohne TLS Port 1883"),
    el("div", { class: "small text-muted mb-2" }, "Weg: " + wegTexte[o.weg]),
    el(
      "details",
      { class: "small" },
      el("summary", {}, "Erweitert"),
      renderMessage(P.ModuleConfig.ModuleConfig_MQTTConfigSchema, m, { skip: ["enabled", "address", "username", "password", "encryptionEnabled", "jsonEnabled", "tlsEnabled", "proxyToClientEnabled"] }),
    ),
  );
  const senden = group(
    "Senden",
    bit("Standort", TX.standort, "Position des Geräts und Wegpunkte"),
    bit("Akku und Gerätewerte", TX.werte, "Akku, Spannung, Laufzeit"),
    bit("Name und Gerätetyp", TX.name),
    bit("Nachrichten", TX.text, "Kanal-Nachrichten und alles Übrige"),
    bit("Daten anderer Geräte im Funknetz", TX.andere, "Bei öffentlichen Servern nur, wenn diese Geräte es erlauben"),
  );
  const holen = group(
    "Holen",
    bit("Uhrzeit", RX.zeit, o.weg === "wlan" ? "Aus dem Internet per WLAN" : "Vom PC oder Handy"),
    bit("Nachrichten", RX.text),
    bit("Standorte anderer Geräte", RX.standort),
    bit("Geholtes ins Funknetz weitergeben", RX.funk, "Braucht Sendezeit"),
  );

  // Kanäle: geändert wird nur, was hier umgestellt wurde
  const neu = new Map();
  const zeilen = state.channels.filter((ch) => ch && ch.role !== 0).map((ch) => {
    const id = "tk-mqtt-ch" + ch.index;
    const s = el("select", { class: "form-select form-select-sm w-auto", id });
    for (const [v, t] of [["0", "aus"], ["1", "senden"], ["2", "holen"], ["3", "senden + holen"]]) s.append(el("option", { value: v }, t));
    const war = (ch.settings?.uplinkEnabled ? 1 : 0) + (ch.settings?.downlinkEnabled ? 2 : 0);
    s.value = String(war);
    s.addEventListener("change", () => (+s.value === war ? neu.delete(ch.index) : neu.set(ch.index, +s.value)));
    return el("div", { class: "d-flex flex-wrap align-items-center justify-content-between gap-2 mb-2" }, el("label", { for: id }, `Kanal ${ch.index} · ${ch.settings?.name || (ch.index ? "ohne Name" : "Standard")}`), s);
  });
  const kanaele = group("Kanäle", ...zeilen, schalter("Inhalt verschlüsselt lassen", m.encryptionEnabled, (an) => (m.encryptionEnabled = an), "Lesen kann nur, wer den Kanal-Schlüssel hat"));

  const speichern = async () => {
    const wahl = (ch) => neu.get(ch.index) ?? (ch.settings?.uplinkEnabled ? 1 : 0) + (ch.settings?.downlinkEnabled ? 2 : 0);
    const aktiv = state.channels.filter((ch) => ch && ch.role !== 0).map(wahl);
    if (m.enabled && !aktiv.some(Boolean)) return o.toast("Bitte unten bei „Kanäle“ mindestens einen Kanal auf senden oder holen stellen.", true);
    if (/^\w+:\/\//.test(m.address)) return o.toast("Bitte die Adresse ohne mqtt:// oder https:// eintragen, z. B. mqtt.example.com:8883.", true);
    if (bytes(m.address) > 63 || bytes(m.username) > 63 || bytes(m.password) > 31) return o.toast("Bitte zuerst die rot markierten Felder prüfen.", true);
    m.proxyToClientEnabled = o.weg === "programm";
    if (!(await o.kiraSpeichern("mqtt|" + maske))) return;
    // Sonst verwirft das Gerät alles, was über MQTT kommt (in Europa ab Werk so eingestellt)
    const lora = state.config.lora;
    const oeffnen = m.enabled && lora?.ignoreMqtt && aktiv.some((w) => w & 2) && maske & (RX.text | RX.standort);
    const ok = await o.withEdit((d) => {
      const alle = [d.setModuleConfig(create(P.ModuleConfig.ModuleConfigSchema, { payloadVariant: { case: "mqtt", value: m } }))];
      for (const [i, w] of neu) {
        const ch = clone(P.Channel.ChannelSchema, state.channels[i]);
        ch.settings.uplinkEnabled = !!(w & 1);
        ch.settings.downlinkEnabled = !!(w & 2);
        state.channels[i] = ch;
        alle.push(d.setChannel(ch));
      }
      if (oeffnen) {
        state.config.lora = clone(P.Config.Config_LoRaConfigSchema, lora);
        state.config.lora.ignoreMqtt = false;
        alle.push(d.setConfig(create(P.Config.ConfigSchema, { payloadVariant: { case: "lora", value: state.config.lora } })));
      }
      return Promise.all(alle);
    });
    if (ok) {
      state.moduleConfig.mqtt = m;
      state.mq = { ...state.mq, maske };
      neu.clear();
    }
  };
  return el("div", {}, o.grid(server, senden, holen, kanaele), o.btn("Speichern", speichern, "primary", "fa-save"));
}
