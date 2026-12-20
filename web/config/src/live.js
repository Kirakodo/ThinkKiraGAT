// ThinkKiraGAT – schlanke Geräteverbindung (USB, Bluetooth) für ThinkKira-Befehle auf Port 287.
// Genutzt von der Seite „Karte & Wegpunkte“.
// SPDX-License-Identifier: GPL-3.0-only
import "./shim.js";
import { MeshDevice } from "@meshtastic/core";
import { TransportSerial as TransportWebSerial } from "./serial.js";
import { TransportWebBluetooth } from "@meshtastic/transport-web-bluetooth";

export const KIRA_PORT = 287;
const CONFIGURED = 7;
const DISCONNECTED = 2;

// Erkennt, wenn das Gerät nicht mehr antwortet (z. B. Neustart bei weiter eingestecktem USB-Kabel):
// nach 10 s Stille ein Lebenszeichen „hb“ (ab 0.7.7), nach 25 s Stille gilt die Verbindung als verloren.
// supported() sagt, ob das Gerät „hb“ kennt; ältere Geräte werden nicht überwacht.
// Schließen darf nicht hängen, wenn das Gerät schon weg ist (Neustart): nach 3 s aufgeben
export const within = (p, ms = 3000) => Promise.race([Promise.resolve(p), new Promise((r) => setTimeout(r, ms))]);

export function watchDevice(device, send, supported, lost) {
  let last = Date.now();
  device.events.onFromRadio.subscribe(() => (last = Date.now()));
  const t = setInterval(() => {
    if (!supported()) return void (last = Date.now());
    const idle = Date.now() - last;
    if (idle > 25000) {
      clearInterval(t);
      lost();
    } else if (idle > 10000) send("hb");
  }, 3000);
  return () => clearInterval(t);
}

export const versionAtLeastV = (v, min) => {
  const a = (v ?? "0").split(".").map(Number),
    b = min.split(".").map(Number);
  for (let i = 0; i < 3; i++) if ((a[i] || 0) !== b[i]) return (a[i] || 0) > b[i];
  return true;
};

export class KiraLink {
  // onText(text): jede ThinkKira-Antwort; onStatus(text, connected): Verbindungszustand
  constructor(onText, onStatus) {
    this.onText = onText;
    this.onStatus = onStatus;
    this.device = null;
    this.kind = null;
  }

  get connected() {
    return !!this.device && this.ready;
  }

  async connect(kind) {
    if (this.device) await this.disconnect();
    this.onStatus("verbinde …", false);
    try {
      // "host": Verbindung des ThinkKira-Programms mitbenutzen (window.ThinkKiraHost, siehe devicebar.js)
      const transport = kind === "host" ? await window.ThinkKiraHost.transport() : kind === "serial" ? await TransportWebSerial.create(115200) : await TransportWebBluetooth.create();
      const device = new MeshDevice(transport);
      this.device = device;
      this.transport = transport;
      this.kind = kind;
      this.ready = false;
      device.events.onMeshPacket.subscribe((p) => {
        const v = p?.payloadVariant?.case === "decoded" ? p.payloadVariant.value : null;
        if (v && v.portnum === KIRA_PORT) {
          const text = new TextDecoder().decode(v.payload);
          if (text.startsWith("m|")) this.version = text.split("|")[2];
          if (text !== "hb") this.onText(text);
        }
      });
      // andere Knoten (für die Karte): Name und Position
      this.nodes = new Map();
      this.myNode = 0;
      device.events.onMyNodeInfo.subscribe((i) => (this.myNode = i.myNodeNum));
      device.events.onNodeInfoPacket.subscribe((n) => {
        this.nodes.set(n.num, { ...this.nodes.get(n.num), ...n });
        this.onNodes?.();
      });
      device.events.onPositionPacket.subscribe((p) => {
        const n = this.nodes.get(p.from) ?? { num: p.from };
        this.nodes.set(p.from, { ...n, position: p.data, lastHeard: Math.floor(Date.now() / 1000) });
        this.onNodes?.();
      });
      device.events.onDeviceStatus.subscribe((s) => {
        if (s === CONFIGURED && !this.ready) {
          this.ready = true;
          this.stopWatch?.();
          this.stopWatch = watchDevice(device, (c) => this.send(c), () => !!this.version, () => {
            if (this.device !== device) return;
            this.cleanup(device, transport);
            this.onStatus("Verbindung verloren (Gerät neu gestartet?)", false);
          });
          this.onStatus("verbunden", true);
        } else if (s === DISCONNECTED && this.device === device && !this.closing) {
          this.cleanup(device, transport);
          this.onStatus("Verbindung verloren", false);
        }
      });
      device.configure().catch(() => {}); // löst erst spät auf; „verbunden“ kommt über den Status
    } catch (e) {
      this.device = null;
      this.onStatus("nicht verbunden", false);
      throw e;
    }
  }

  // Befehl ans Gerät (Meshtastic-Warteschlange hält die Reihenfolge ein)
  send(cmd) {
    if (!this.device) return;
    this.device.sendPacket(new TextEncoder().encode(cmd), KIRA_PORT, "self", 0, false, false).catch((e) => console.warn(e));
  }

  async cleanup(device, transport) {
    this.stopWatch?.();
    this.stopWatch = null;
    if (this.device === device) {
      this.version = null;
      this.device = null;
      this.ready = false;
    }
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

  async disconnect() {
    this.closing = true;
    await this.cleanup(this.device, this.transport);
    this.closing = false;
    this.onStatus("nicht verbunden", false);
  }
}
