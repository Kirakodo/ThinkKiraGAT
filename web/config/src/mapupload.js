// ThinkKiraGAT – Offline-Karte (.tkm, wie ThinkKiraM5) aufs Gerät übertragen. Übernommen aus dem Konfigurator von ThinkKiraM5.
// Protokoll (Port 287): mapb|bytes → k|ready · mapd|offset|base64 → k|a|bytes · mapq → k|a|bytes|erwartet|läuft|… · mape → k|ok
// SPDX-License-Identifier: GPL-3.0-only
import { create, toBinary } from "@bufbuild/protobuf";
import { Protobuf } from "@meshtastic/core";
import { deFehler } from "./form.js";

const P = Protobuf;
const KIRA_PORT = 287;
const CH = 162; // 162 Byte → 216 Zeichen Base64; mit „mapd|offset|“ höchstens 228 Byte (Meshtastic erlaubt 233 je Paket)
const kb = (n) => Math.round(n / 1024);

export const isTkm = (bytes) => bytes.length >= 40 && new TextDecoder().decode(bytes.subarray(0, 4)) === "TKM1";

export class MapUpload {
  // getDevice(): MeshDevice, getMyNode(): Knotennummer
  constructor(getDevice, getMyNode) {
    this.getDevice = getDevice;
    this.getMyNode = getMyNode;
    this.waiter = null;
    this.log = [];
    this.t0 = 0;
    this.resume = null; // Name der zuletzt unterbrochenen Datei
  }

  mlog(...t) {
    this.log.push(((Date.now() - this.t0) / 1000).toFixed(1) + " s  " + t.join(" "));
    if (this.log.length > 300) this.log.splice(1, 1);
  }

  // Antwort des Geräts einspeisen (ganze Textzeile). Gibt true zurück, wenn es eine Karten-Antwort war.
  onText(text) {
    const [kind, a, b, ...rest] = text.split("|");
    if (kind === "err") {
      this.mlog("Gerät meldet:", a);
      this.waiter?.reject(new Error(a));
      return false;
    }
    if (kind !== "k") return false;
    if (a === "ready") this.waiter?.resolve("ready");
    else if (a === "ok") this.waiter?.resolve("ok");
    else if (a === "info") this.waiter?.resolve({ info: true, size: +b });
    else if (a === "none") this.waiter?.resolve({ info: false, size: 0 });
    else if (a === "a")
      this.waiter?.resolve(
        rest.length >= 2 ? { got: +b, expected: +rest[0], up: rest[1] === "1", diag: rest.length >= 6 ? `frei ${rest[2]}, Befehle ${rest[3]}, verzögert ${rest[4]}, verloren ${rest[5]}` : "" } : +b,
      );
    return true;
  }

  // Wartet auf eine Antwort, die accept(antwort) erfüllt; andere (verspätete Quittungen) werden übergangen
  wait(ms, text, accept = () => true) {
    return new Promise((resolve, reject) => {
      this.waiter = { resolve: (v) => accept(v) && resolve(v), reject };
      setTimeout(() => reject(new Error(text)), ms);
    }).finally(() => (this.waiter = null));
  }

  // Schnelles Senden direkt in den Datenstrom: die Meshtastic-Warteschlange wartet 200 ms je Paket,
  // für tausende Kartenstücke zu langsam. Die Warteschlange solange sperren, sonst bleibt sie hängen.
  async fastSend(cmds) {
    const dev = this.getDevice();
    const q = dev.queue;
    const t0 = Date.now();
    while (q?.lock && Date.now() - t0 < 15000) await new Promise((r) => setTimeout(r, 20));
    if (q) q.lock = true; // nach 15 s gilt eine hängende Sperre als verwaist
    let writer;
    try {
      writer = dev.transport.toDevice.getWriter();
      for (const cmd of cmds) {
        const packet = create(P.Mesh.MeshPacketSchema, {
          payloadVariant: { case: "decoded", value: { payload: new TextEncoder().encode(cmd), portnum: KIRA_PORT } },
          from: this.getMyNode(),
          to: this.getMyNode(),
          id: Math.floor(Math.random() * 0x7fffffff) + 1,
          wantAck: false,
        });
        await writer.write(toBinary(P.Mesh.ToRadioSchema, create(P.Mesh.ToRadioSchema, { payloadVariant: { case: "packet", value: packet } })));
      }
    } finally {
      writer?.releaseLock();
      if (q) {
        q.lock = false;
        if (q.queue?.some((x) => !x.sent)) q.processQueue(dev.transport.toDevice).catch((e) => console.warn(e));
      }
    }
  }

  // Stand im Gerät: { got, expected, up, diag } oder null
  async query() {
    const w = this.wait(4000, "keine Quittung", (r) => typeof r === "object");
    await this.fastSend(["mapq"]);
    try {
      const r = await w;
      return typeof r === "object" ? r : { got: r, expected: 0, up: false };
    } catch {
      return null;
    }
  }

  // Karte im Gerät: { info, size } oder null (keine Antwort)
  async info() {
    const w = this.wait(5000, "keine Antwort", (r) => typeof r === "object" && "info" in r);
    await this.fastSend(["mapi"]);
    try {
      return await w;
    } catch {
      return null;
    }
  }

  // Überträgt die Karte. o: { label, onProgress(sent, total), cancelled() }. Wirft bei Fehler (deutsche Meldung).
  async upload(bytes, o = {}) {
    const label = o.label ?? "Karte";
    const cancelled = o.cancelled ?? (() => false);
    if (!isTkm(bytes)) throw deFehler("Das ist keine ThinkKira-Kartendatei (.tkm).");
    this.log.length = 0;
    this.t0 = Date.now();
    this.mlog("Start", label, bytes.length, "Byte");
    let pos = 0;
    // Unterbrochene Übertragung derselben Datei? Dann dort weitermachen.
    const st = await this.query();
    this.mlog("Stand im Gerät:", st ? `${st.got}/${st.expected} läuft=${st.up} ${st.diag ?? ""}` : "keine Antwort");
    if (st?.up && st.expected === bytes.length && st.got > 0 && st.got < bytes.length && this.resume === label) {
      pos = st.got;
      this.mlog("Setze fort bei", pos);
    } else {
      for (let i = 0; ; i++) {
        const ready = this.wait(10000, "Das Gerät antwortet nicht auf den Kartenstart. Bitte Gerät neu starten und erneut verbinden.", (r) => r === "ready");
        await this.fastSend(["mapb|" + bytes.length]);
        try {
          await ready;
          this.mlog("Gerät bereit");
          break;
        } catch (e) {
          this.mlog("Kartenstart ohne Antwort, Versuch", i + 1, e.message);
          if (i >= 2 || cancelled()) throw e;
        }
      }
    }
    this.resume = label;
    // Stop-and-Wait: ein Stück senden, Gerät quittiert mit seinem Stand (k|a|bytes), dort weitermachen.
    let fails = 0, shown = pos;
    while (pos < bytes.length) {
      if (cancelled()) throw deFehler("Abgebrochen.");
      let bin = "";
      for (const c of bytes.subarray(pos, pos + CH)) bin += String.fromCharCode(c);
      const ack = this.wait(2500, "keine Quittung", (r) => typeof r === "number" && r > pos);
      await this.fastSend(["mapd|" + pos + "|" + btoa(bin)]);
      let got;
      try {
        got = await ack;
      } catch (e) {
        this.mlog("keine Quittung bei", pos, "Versuch", fails + 1);
        if (e.message !== "keine Quittung") throw e;
        if (++fails > 36)
          throw deFehler(
            `Das Gerät quittiert seit 90 Sekunden nicht mehr (bei ${kb(pos)} von ${kb(bytes.length)} KB). Gerät neu starten, neu verbinden und nochmal übertragen – es geht dann an dieser Stelle weiter.`,
          );
        if (fails % 3 === 0) {
          const s = await this.query();
          this.mlog("Stand im Gerät:", s ? `${s.got}/${s.expected} läuft=${s.up} ${s.diag ?? ""}` : "keine Antwort");
          if (s && !s.up) throw deFehler("Das Gerät hat den Kartenempfang abgebrochen. Bitte nochmal übertragen.");
          if (s) pos = s.got;
        }
        continue;
      }
      fails = 0;
      pos = got;
      if (pos - shown >= 4096 || pos >= bytes.length) {
        shown = pos;
        o.onProgress?.(pos, bytes.length);
      }
    }
    this.mlog("alle Daten übertragen");
    let ok = false;
    for (let i = 0; i < 4 && !ok; i++) {
      const done = this.wait(15000, "Das Gerät hat das Ende nicht bestätigt.", (r) => r === "ok");
      await this.fastSend(["mape"]);
      try {
        await done;
        ok = true;
      } catch (e) {
        this.mlog("Abschluss ohne Bestätigung, Versuch", i + 1, e.message);
        if (!e.message.includes("bestätigt")) throw e;
      }
    }
    this.resume = null;
    // Gegenprobe: liegt die Karte wirklich vollständig im Gerät? (Früher galt „alles empfangen“ schon als fertig,
    // auch wenn das Gerät die Datei danach verworfen hatte.)
    let inf = await this.info();
    if (!inf) inf = await this.info();
    this.mlog("Karte im Gerät:", inf ? (inf.info ? inf.size + " Byte" : "keine") : "keine Antwort");
    if (inf && (!inf.info || inf.size !== bytes.length))
      throw deFehler(
        inf.info
          ? `Die Karte im Gerät ist unvollständig (${kb(inf.size)} von ${kb(bytes.length)} KB). Bitte nochmal übertragen.`
          : "Das Gerät hat die Karte nicht gespeichert. Bitte nochmal übertragen.",
      );
    if (!ok && !inf) throw deFehler("Alle Daten sind übertragen, aber das Gerät hat den Abschluss nicht bestätigt. Gerät trennen, neu verbinden und unter Karte nachsehen.");
    this.mlog("fertig");
    return true;
  }
}
