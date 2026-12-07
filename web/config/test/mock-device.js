// Testhilfe: simuliert ein GAT562 mit ThinkKiraGAT-Firmware (Befehle wie src/custom/KiraCmd.cpp) über ein falsches navigator.serial.
// Nur für Browser-Tests (vite build -c vite.test.config.js), wird nicht ausgeliefert.
import { create, toBinary, fromBinary } from "@bufbuild/protobuf";
import { Protobuf } from "@meshtastic/core";

const P = Protobuf;
const MY = 0x1234abcd;
const log = (window.__mockLog = []);

function frame(msg) {
  const b = toBinary(P.Mesh.FromRadioSchema, create(P.Mesh.FromRadioSchema, msg));
  return new Uint8Array([0x94, 0xc3, b.length >> 8, b.length & 0xff, ...b]);
}

function kiraPacket(text) {
  return frame({
    payloadVariant: {
      case: "packet",
      value: create(P.Mesh.MeshPacketSchema, {
        from: MY,
        to: MY,
        payloadVariant: { case: "decoded", value: { portnum: 287, payload: new TextEncoder().encode(text) } },
      }),
    },
  });
}

function configFrames(id) {
  const C = P.Config;
  return [
    frame({ payloadVariant: { case: "myInfo", value: { myNodeNum: MY } } }),
    frame({ payloadVariant: { case: "nodeInfo", value: { num: MY, user: { longName: "Sven GAT", shortName: "SVG", hwModel: 107 } } } }),
    frame({ payloadVariant: { case: "nodeInfo", value: { num: 0x0badf00d, user: { longName: "Anna Wandern", shortName: "ANN", hwModel: 107 }, position: { latitudeI: 523950000, longitudeI: 130700000 }, lastHeard: Math.floor(Date.now() / 1000) - 300, snr: 6.5, hopsAway: 0, deviceMetrics: { batteryLevel: 77 } } } }),
    frame({ payloadVariant: { case: "metadata", value: { firmwareVersion: "2.8.3.test", hwModel: 107, hasWifi: false, hasBluetooth: true } } }),
    frame({ payloadVariant: { case: "config", value: create(C.ConfigSchema, { payloadVariant: { case: "device", value: { role: 0 } } }) } }),
    frame({ payloadVariant: { case: "config", value: create(C.ConfigSchema, { payloadVariant: { case: "lora", value: { region: 3, modemPreset: 0 } } }) } }),
    frame({ payloadVariant: { case: "config", value: create(C.ConfigSchema, { payloadVariant: { case: "network", value: { wifiSsid: "Altes-Netz" } } }) } }),
    frame({ payloadVariant: { case: "channel", value: { index: 0, role: 1, settings: { name: "" } } } }),
    ...["position", "power", "display", "bluetooth", "security"].map((k) => frame({ payloadVariant: { case: "config", value: create(C.ConfigSchema, { payloadVariant: { case: k, value: {} } }) } })),
    ...P.ModuleConfig.ModuleConfigSchema.fields.map((f) => frame({ payloadVariant: { case: "moduleConfig", value: create(P.ModuleConfig.ModuleConfigSchema, { payloadVariant: { case: f.localName, value: {} } }) } })),
    frame({ payloadVariant: { case: "configCompleteId", value: id } }),
    frame({
      payloadVariant: {
        case: "packet",
        value: create(P.Mesh.MeshPacketSchema, { from: 0x0badf00d, to: 0xffffffff, channel: 0, rxTime: Math.floor(Date.now() / 1000), payloadVariant: { case: "decoded", value: { portnum: 1, payload: new TextEncoder().encode("Hallo vom Test!") } } }),
      },
    }),
  ];
}


// Nachbau von KiraCmd.cpp (0.8.0). window.__mockVersion = "0.7.1" spielt die alte Firmware (nur kget/kset/map*).
class Kira {
  constructor(send) {
    this.out = send;
    this.wps = [{ name: "Haus", lat: 523906000, lon: 130645000, t: 0 }];
    this.routes = [];
    this.tracks = [{ id: 1, start: 1764300000, pts: Array.from({ length: 40 }, (_, i) => [Math.round(523906000 + 40000 * Math.sin(i / 6.4)), Math.round(130645000 + 60000 * (1 - Math.cos(i / 6.4))), 1764300000 + 30 * i]) }];
    this.running = -1;
    this.target = "";
    this.follow = 0;
    this.arrive = 20;
    this.map = 0;
    this.rteNo = -1;
    this.rteIdx = -1;
  }
  reply(t) {
    if (new TextEncoder().encode(t).length > 233) throw new Error("Antwort zu groß");
    this.out(t);
  }
  wpl() {
    this.wps.forEach((w, i) => this.reply(`p|${i}|${w.name}|${w.lat}|${w.lon}|${w.t}`));
    this.reply(`p|end|${this.wps.length}|${this.arrive}|${this.target}|${this.follow}`);
  }
  tls() {
    for (const t of this.tracks) this.reply(`tk|${t.id}|${t.start}|${t.pts.length}|${this.running === t.id ? 1 : 0}`);
    this.reply("tk|end");
  }
  handle(cmd) {
    const v = window.__mockVersion ?? "0.8.0";
    const old = v !== "0.8.0";
    const f = cmd.split("|");
    if (cmd === "kget") return this.reply("k|end|" + v);
    if (cmd.startsWith("map") && !cmd.startsWith("mapfollow|")) return this.mapCmd(f);
    if (old) return this.reply("err|unbekannter Befehl");
    if (cmd === "get") return this.reply("m|kira|" + v);
    if (cmd === "hb") return this.reply("hb");
    if (cmd === "pos") return this.reply("P|523906000|130645000|1|9|1764300000");
    if (cmd === "wpl") return this.wpl();
    if (cmd.startsWith("rt")) return this.route(cmd, f);
    if (cmd === "trk" || cmd.startsWith("trk|")) {
      let id = cmd[3] === "|" ? +f[1] : this.running >= 0 ? this.running : this.tracks.at(-1)?.id ?? -1;
      const t = this.tracks.find((x) => x.id === id);
      const pts = t?.pts ?? [];
      let s = "t|";
      for (const p of pts) {
        s += p.join(",") + "\n";
        if (s.length >= 180) {
          this.reply(s);
          s = "t|";
        }
      }
      if (s.length > 2) this.reply(s);
      return this.reply("t|end|" + pts.length);
    }
    if (cmd === "tls") return this.tls();
    if (cmd === "tron" || cmd === "troff") {
      if (cmd === "tron" && this.running < 0) {
        const id = (this.tracks.at(-1)?.id ?? 0) + 1;
        if (this.tracks.length >= 5) this.tracks.shift();
        this.tracks.push({ id, start: 1764400000, pts: [] });
        this.running = id;
      } else if (cmd === "troff" && this.running >= 0) {
        if (!this.tracks.find((t) => t.id === this.running)?.pts.length) this.tracks = this.tracks.filter((t) => t.id !== this.running);
        this.running = -1;
      }
      return this.tls();
    }
    if (cmd === "trc") {
      this.tracks = [];
      this.running = -1;
      return this.reply("t|cleared");
    }
    if (cmd.startsWith("trc|")) {
      this.tracks = this.tracks.filter((t) => t.id !== +f[1]);
      return this.tls();
    }
    if (cmd.startsWith("mapfollow|")) {
      this.follow = +f[1] % 3;
      return this.wpl();
    }
    if (cmd.startsWith("arrive|")) {
      this.arrive = Math.max(5, Math.min(500, +f[1]));
      return this.wpl();
    }
    if (cmd.startsWith("wp")) {
      const k = cmd.slice(0, 3);
      let ok = true;
      if (k === "wpa" || k === "wpq") {
        ok = f.length >= 4;
        if (ok) this.wps.push({ name: f[1], lat: +f[2], lon: +f[3], t: 0 });
        if (k === "wpq") return;
      } else if (k === "wpx") this.wps = [];
      else if (k === "wpd") ok = !!this.wps[+f[1]] && !!this.wps.splice(+f[1], 1);
      else if (k === "wpg") (ok = !!this.wps[+f[1]]) && (this.target = this.wps[+f[1]].name);
      else if (k === "wpr") (ok = !!this.wps[+f[1]]) && (this.wps[+f[1]].name = f[2]);
      if (!ok) this.reply("err|Wegpunkt: Aktion nicht möglich (ungültig oder nicht gefunden)");
      return this.wpl();
    }
    window.__unknown = (window.__unknown ?? []).concat(cmd);
    return this.reply("err|unbekannter Befehl");
  }
  route(cmd, f) {
    if (cmd === "rtb" || cmd.startsWith("rtb|")) return void (this.buf = { name: (f[1] || "Route").slice(0, 19), pts: [] });
    if (cmd.startsWith("rta|")) {
      if (this.buf && this.buf.pts.length < 40 && f.length >= 4) this.buf.pts.push([f[1].slice(0, 19), +f[2], +f[3]]);
      return;
    }
    if (cmd === "rte") {
      if (!this.buf) return this.reply("err|Route nicht gespeichert (höchstens 12 Routen)");
      const i = this.routes.findIndex((r) => r.name === this.buf.name);
      if (i >= 0) this.routes[i] = this.buf;
      else if (this.routes.length >= 12) return this.reply("err|Route nicht gespeichert (höchstens 12 Routen)");
      else this.routes.push(this.buf);
      const n = this.buf.pts.length;
      this.buf = null;
      return this.reply(`R|ok|${n}|${this.routes.length}`);
    }
    if (cmd === "rtd" || cmd.startsWith("rtd|")) {
      const n = f[1] ?? "";
      if (!n) this.routes = [];
      else if (!this.routes.some((r) => r.name === n)) return this.reply("err|Route nicht gefunden");
      else this.routes = this.routes.filter((r) => r.name !== n);
      return this.reply(`R|ok|0|${this.routes.length}`);
    }
    if (cmd === "rtl") {
      for (const r of this.routes) {
        this.reply("R|#|" + r.name);
        for (const p of r.pts) this.reply(`R|${p[0]}|${p[1]}|${p[2]}`);
      }
      return this.reply(`R|end|${this.routes.length}|${this.rteNo}|${this.rteIdx}`);
    }
    window.__unknown = (window.__unknown ?? []).concat(cmd);
    this.reply("err|unbekannter Befehl");
  }
  mapCmd(f) {
    const c = f[0];
    if (c === "mapb") {
      if (+f[1] > 892 * 1024) return this.reply("err|Karte: Karte zu groß");
      Object.assign(this, { mapBytes: 0, mapTotal: +f[1], mapUp: true });
      return this.reply("k|ready");
    }
    if (c === "mapd") {
      if (+f[1] === this.mapBytes) this.mapBytes += atob(f[2].replace(/-/g, "+").replace(/_/g, "/")).length;
      return this.reply("k|a|" + this.mapBytes);
    }
    if (c === "mapq") return this.reply(`k|a|${this.mapBytes ?? 0}|${this.mapTotal ?? 0}|${this.mapUp ? 1 : 0}`);
    if (c === "mape") {
      if (this.mapBytes !== this.mapTotal) return this.reply("err|Karte: unvollständig");
      this.map = this.mapBytes;
      this.mapUp = false;
      return this.reply("k|ok|" + this.map);
    }
    if (c === "mapx") {
      this.map = 0;
      return this.reply("k|none|" + 917504);
    }
    if (c === "mapi") return this.reply(this.map ? `k|info|${this.map}|2|522600000|129500000|524500000|133200000|917504` : "k|none|917504");
    this.reply("err|unbekannter Befehl");
  }
}

class FakePort {
  async open() {
    if (this.readable || this.writable) throw new DOMException("The port is already open.", "InvalidStateError");
    this.readable = new ReadableStream({ start: (c) => (this.ctrl = c) });
    this.kira = new Kira((t) => this.send(kiraPacket(t)));
    let buf = [];
    this.writable = new WritableStream({
      write: (chunk) => {
        buf.push(...chunk);
        while (buf.length >= 4) {
          const i = buf.findIndex((x, k) => x === 0x94 && buf[k + 1] === 0xc3);
          if (i < 0) return void (buf = []);
          if (i > 0) buf = buf.slice(i);
          const len = (buf[2] << 8) | buf[3];
          if (buf.length < 4 + len) return;
          this.handle(new Uint8Array(buf.slice(4, 4 + len)));
          buf = buf.slice(4 + len);
        }
      },
    });
  }
  send(bytes) {
    setTimeout(() => this.ctrl?.enqueue(bytes), 5);
  }
  handle(bytes) {
    const m = fromBinary(P.Mesh.ToRadioSchema, bytes);
    const v = m.payloadVariant;
    log.push(v.case);
    if (v.case === "wantConfigId") configFrames(v.value).forEach((f) => this.send(f));
    if (v.case === "packet" && v.value.payloadVariant.case === "decoded" && v.value.payloadVariant.value.portnum === 287) {
      const cmd = new TextDecoder().decode(v.value.payloadVariant.value.payload);
      log.push("kira:" + cmd);
      this.kira.handle(cmd);
    }
  }
  async close() {
    this.readable = this.writable = null;
  }
  getInfo() {
    return {};
  }
}

export const fakePort = new FakePort();
Object.defineProperty(navigator, "serial", {
  value: { requestPort: async () => fakePort, getPorts: async () => [fakePort], addEventListener() {}, removeEventListener() {} },
});
